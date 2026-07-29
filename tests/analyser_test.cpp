#include "rook/analyser.hpp"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <signal.h>
#include <stop_token>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

using namespace std::chrono_literals;

constexpr std::string_view initial_fen =
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

class TestSuite {
  public:
    void check(const bool condition, const std::string& message) {
        ++checks_;
        if (!condition) {
            ++failures_;
            std::cerr << "not ok " << checks_ << " - " << message << '\n';
        }
    }

    template <typename Exception, typename Function>
    void check_throws(Function&& function, const std::string& message) {
        bool caught = false;
        try {
            std::forward<Function>(function)();
        } catch (const Exception&) {
            caught = true;
        } catch (...) {
        }
        check(caught, message);
    }

    [[nodiscard]] int finish() const {
        if (failures_ == 0) {
            std::cout << "analyser: " << checks_ << " checks passed\n";
            return EXIT_SUCCESS;
        }
        std::cerr << "analyser: " << failures_ << " of " << checks_
                  << " checks failed\n";
        return EXIT_FAILURE;
    }

  private:
    int checks_ = 0;
    int failures_ = 0;
};

class TemporaryDirectory final {
  public:
    TemporaryDirectory() {
        std::string pattern = "/tmp/rook-analyser-test.XXXXXX";
        const char* created = ::mkdtemp(pattern.data());
        if (created == nullptr) {
            throw std::runtime_error("cannot create analyser test directory");
        }
        path_ = created;
    }

    ~TemporaryDirectory() {
        std::error_code error;
        static_cast<void>(std::filesystem::remove_all(path_, error));
    }

    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

    [[nodiscard]] std::string file(const std::string_view name) const {
        return path_ + "/" + std::string(name);
    }

  private:
    std::string path_;
};

class ScopedEnvironment final {
  public:
    ScopedEnvironment(std::string name, const std::string& value)
        : name_(std::move(name)) {
        if (const char* previous = std::getenv(name_.c_str()); previous != nullptr) {
            previous_ = previous;
        }
        if (::setenv(name_.c_str(), value.c_str(), 1) != 0) {
            throw std::runtime_error("cannot configure analyser test environment");
        }
    }

    ~ScopedEnvironment() {
        if (previous_.has_value()) {
            static_cast<void>(::setenv(name_.c_str(), previous_->c_str(), 1));
        } else {
            static_cast<void>(::unsetenv(name_.c_str()));
        }
    }

    ScopedEnvironment(const ScopedEnvironment&) = delete;
    ScopedEnvironment& operator=(const ScopedEnvironment&) = delete;

  private:
    std::string name_;
    std::optional<std::string> previous_;
};

std::vector<std::string> read_lines(const std::string& path) {
    std::ifstream input(path);
    std::vector<std::string> lines;
    for (std::string line; std::getline(input, line);) {
        lines.push_back(std::move(line));
    }
    return lines;
}

std::optional<pid_t> wait_for_pid(const std::string& path) {
    for (int attempt = 0; attempt < 200; ++attempt) {
        std::ifstream input(path);
        long value = 0;
        if (input >> value && value > 0 &&
            value <= static_cast<long>(std::numeric_limits<pid_t>::max())) {
            return static_cast<pid_t>(value);
        }
        std::this_thread::sleep_for(5ms);
    }
    return std::nullopt;
}

bool process_exists(const pid_t process) {
    return ::kill(process, 0) == 0 || errno == EPERM;
}

bool wait_for_process_exit(const pid_t process) {
    for (int attempt = 0; attempt < 200; ++attempt) {
        if (!process_exists(process)) {
            return true;
        }
        std::this_thread::sleep_for(5ms);
    }
    return !process_exists(process);
}

void check_no_orphan(TestSuite& suite,
                     const std::optional<pid_t> process,
                     const std::string& message) {
    const bool exited = process.has_value() && wait_for_process_exit(*process);
    suite.check(process.has_value(), message + " records its descendant");
    suite.check(exited, message + " leaves no descendant process");
    if (process.has_value() && !exited) {
        static_cast<void>(::kill(*process, SIGKILL));
    }
}

rook::AnalysisRequest request(const int depth = 1, const int multi_pv = 3) {
    rook::AnalysisRequest result;
    result.id = 17;
    result.fen = std::string(initial_fen);
    result.position_hash = rook::position_hash(result.fen);
    result.depth = depth;
    result.multi_pv = multi_pv;
    return result;
}

class SlowAnalyser final : public rook::Analyser {
  public:
    [[nodiscard]] bool available() const noexcept override { return true; }

    [[nodiscard]] std::string identity() const override {
        return "test analyser";
    }

    [[nodiscard]] rook::AnalysisResult analyse(
        const rook::AnalysisRequest& analysis_request,
        const std::stop_token stop_token) override {
        for (int count = 0; count < 100; ++count) {
            if (stop_token.stop_requested()) {
                rook::AnalysisResult cancelled;
                cancelled.request = analysis_request;
                cancelled.cancelled = true;
                return cancelled;
            }
            std::this_thread::sleep_for(1ms);
        }
        rook::AnalysisResult result;
        result.request = analysis_request;
        result.engine = identity();
        result.best_move = analysis_request.fen;
        return result;
    }
};

class CallbackAnalyser final : public rook::Analyser {
  public:
    [[nodiscard]] bool available() const noexcept override { return true; }

    [[nodiscard]] std::string identity() const override {
        return "callback analyser";
    }

    [[nodiscard]] rook::AnalysisResult analyse(
        const rook::AnalysisRequest& analysis_request,
        const std::stop_token stop_token) override {
        rook::AnalysisResult result;
        result.request = analysis_request;
        result.engine = identity();
        if (analysis_request.fen != "first") {
            result.best_move = analysis_request.fen;
            return result;
        }

        entered.store(true);
        std::stop_callback callback{stop_token, [this, id = analysis_request.id] {
                                        callback_ran.store(true);
                                        callback_saw_busy.store(
                                            worker->busy(id));
                                    }};
        while (!stop_token.stop_requested()) {
            std::this_thread::sleep_for(1ms);
        }
        result.cancelled = true;
        return result;
    }

    rook::AnalysisWorker* worker = nullptr;
    std::atomic<bool> entered = false;
    std::atomic<bool> callback_ran = false;
    std::atomic<bool> callback_saw_busy = false;
};

void test_scores_and_hashes(TestSuite& suite) {
    suite.check(rook::AnalysisScore{}.text() == "?", "unknown score");
    suite.check(
        rook::AnalysisScore{rook::ScoreKind::centipawns, 34}.text() == "0.34",
        "positive centipawn score");
    suite.check(
        rook::AnalysisScore{rook::ScoreKind::centipawns, -125}.text() == "-1.25",
        "negative centipawn score");
    suite.check(rook::AnalysisScore{rook::ScoreKind::mate, -3}.text() == "M-3",
                "mate score");
    suite.check(rook::position_hash("a") == rook::position_hash("a"),
                "position hash is deterministic");
    suite.check(rook::position_hash("a") != rook::position_hash("b"),
                "position hash distinguishes input");
}

void test_worker_discards_stale_results(TestSuite& suite) {
    rook::AnalysisWorker worker{std::make_unique<SlowAnalyser>()};
    suite.check_throws<std::invalid_argument>(
        [&] {
            static_cast<void>(worker.submit(
                std::string(initial_fen), 1, 1, {"e2e4", "d2d4"}));
        },
        "worker rejects a restricted search it cannot fully score");
    const auto first = worker.submit("first", 1, 1);
    std::this_thread::sleep_for(10ms);
    const auto second = worker.submit("second", 1, 1);
    suite.check(first != second, "request identifiers increase");

    for (int attempt = 0; attempt < 400 && worker.busy(second); ++attempt) {
        std::this_thread::sleep_for(1ms);
    }
    const auto result = worker.poll(second);
    suite.check(result.has_value(), "latest result becomes available");
    suite.check(result.has_value() && result->best_move == "second",
                "latest request wins");
    suite.check(!worker.poll(first).has_value(), "stale result is discarded");

    const auto third = worker.submit("third", 1, 1);
    worker.cancel();
    std::this_thread::sleep_for(10ms);
    suite.check(!worker.poll(third).has_value(), "cancelled result is discarded");
}

void test_stop_callbacks_run_outside_lock(TestSuite& suite) {
    auto analyser = std::make_unique<CallbackAnalyser>();
    auto* callback_analyser = analyser.get();
    rook::AnalysisWorker worker{std::move(analyser)};
    callback_analyser->worker = &worker;

    static_cast<void>(worker.submit("first", 1, 1));
    for (int attempt = 0; attempt < 200 && !callback_analyser->entered.load();
         ++attempt) {
        std::this_thread::sleep_for(1ms);
    }
    const auto second = worker.submit("second", 1, 1);
    suite.check(callback_analyser->callback_ran.load(),
                "replacing work invokes the stop callback");
    suite.check(callback_analyser->callback_saw_busy.load(),
                "stop callback can re-enter the worker without deadlock");

    for (int attempt = 0; attempt < 200 && worker.busy(second); ++attempt) {
        std::this_thread::sleep_for(1ms);
    }
    suite.check(worker.poll(second).has_value(),
                "replacement work completes after callback cancellation");
}

void test_uci_adapter(TestSuite& suite,
                      const std::string& engine_path,
                      const TemporaryDirectory& temporary) {
    const auto log_path = temporary.file("protocol.log");
    ScopedEnvironment log{"ROOK_FAKE_LOG", log_path};
    ScopedEnvironment require_option{"ROOK_FAKE_REQUIRE_OPTION", "1"};
    ScopedEnvironment mode{"ROOK_FAKE_MODE", "normal"};

    rook::UciAnalyser analyser{engine_path, 2s};
    suite.check(analyser.available(), "fake UCI engine is executable");
    rook::UciAnalyser directory{"/tmp", 2s};
    suite.check(!directory.available(), "an executable directory is not an engine");

    auto analysis_request = request();
    analysis_request.fen =
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w qkQK - 0 1";
    analysis_request.position_hash = rook::position_hash(analysis_request.fen);
    const auto result = analyser.analyse(analysis_request, {});
    suite.check(result.request.id == 17, "request identity is retained");
    suite.check(result.engine == "ROOK Fake Engine", "engine identity is captured");
    suite.check(result.best_move == "e2e4", "best move is parsed");
    suite.check(result.lines.size() == 3,
                "multiple principal variations are parsed");
    suite.check(!result.lines.empty() && result.lines[0].score.value == 20,
                "centipawn value is parsed");
    suite.check(!result.lines.empty() && result.lines[0].moves.size() == 2 &&
                    result.lines[0].moves[0] == "e2e4",
                "principal variation moves are parsed");

    const std::vector<std::string> expected{
        "uci",
        "setoption name MultiPV value 3",
        "isready",
        "position fen " + std::string(initial_fen),
        "go depth 1",
        "quit",
    };
    suite.check(read_lines(log_path) == expected,
                "UCI options precede readiness and FEN is canonical");
}

void test_restricted_root_search(TestSuite& suite,
                                 const std::string& engine_path,
                                 const TemporaryDirectory& temporary) {
    const auto log_path = temporary.file("restricted.log");
    ScopedEnvironment log{"ROOK_FAKE_LOG", log_path};
    ScopedEnvironment mode{"ROOK_FAKE_MODE", "normal"};
    rook::UciAnalyser analyser{engine_path, 2s};

    auto restricted = request(1, 2);
    restricted.search_moves = {"d2d4", "g1f3"};
    const auto result = analyser.analyse(restricted, {});
    suite.check(result.request.search_moves == restricted.search_moves,
                "restricted root moves are retained in the result");
    suite.check(result.lines.size() == 2 &&
                    result.lines[0].moves.front() == "d2d4" &&
                    result.lines[1].moves.front() == "g1f3",
                "every requested root receives an exact scored line");
    suite.check(result.best_move == "d2d4",
                "best move is selected from the restricted roots");
    const auto protocol = read_lines(log_path);
    suite.check(std::find(protocol.begin(), protocol.end(),
                          "go depth 1 searchmoves d2d4 g1f3") != protocol.end(),
                "the UCI go command carries all requested roots last");

    {
        const auto invalid_log = temporary.file("invalid-root.log");
        ScopedEnvironment invalid_log_environment{"ROOK_FAKE_LOG", invalid_log};
        auto invalid = request(1, 1);
        invalid.search_moves = {"e2e5"};
        suite.check_throws<std::invalid_argument>(
            [&] { static_cast<void>(analyser.analyse(invalid, {})); },
            "an illegal requested root is rejected before engine launch");
        suite.check(!std::filesystem::exists(invalid_log),
                    "invalid requested roots send no UCI input");
    }
    {
        ScopedEnvironment ignored{"ROOK_FAKE_MODE", "ignored-roots"};
        auto forced = request(1, 1);
        forced.search_moves = {"d2d4"};
        suite.check_throws<std::runtime_error>(
            [&] { static_cast<void>(analyser.analyse(forced, {})); },
            "an engine that ignores requested roots is rejected");
    }
    {
        ScopedEnvironment bounded{"ROOK_FAKE_MODE", "bound-only"};
        auto forced = request(1, 1);
        forced.search_moves = {"d2d4"};
        suite.check_throws<std::runtime_error>(
            [&] { static_cast<void>(analyser.analyse(forced, {})); },
            "a bound-only score is not presented as an exact evaluation");
    }
    {
        ScopedEnvironment empty{"ROOK_FAKE_MODE", "bestmove-only"};
        auto forced = request(1, 1);
        forced.search_moves = {"d2d4"};
        suite.check_throws<std::runtime_error>(
            [&] { static_cast<void>(analyser.analyse(forced, {})); },
            "a best move without a scored line is rejected");
    }
}

void test_hostile_protocol_data(TestSuite& suite,
                                const std::string& engine_path,
                                const TemporaryDirectory& temporary) {
    const auto injection_log = temporary.file("injection.log");
    {
        ScopedEnvironment log{"ROOK_FAKE_LOG", injection_log};
        rook::UciAnalyser analyser{engine_path, 2s};
        auto injected = request();
        injected.fen += "\nquit";
        suite.check_throws<std::invalid_argument>(
            [&] { static_cast<void>(analyser.analyse(injected, {})); },
            "FEN command injection is rejected");
    }
    suite.check(!std::filesystem::exists(injection_log) ||
                    read_lines(injection_log).empty(),
                "invalid FEN is rejected before the engine starts");

    {
        ScopedEnvironment mode{"ROOK_FAKE_MODE", "parser"};
        rook::UciAnalyser analyser{engine_path, 2s};
        const auto result = analyser.analyse(request(3, 2), {});
        suite.check(result.lines.size() == 2,
                    "out-of-range and illegal principal variations are ignored");
        suite.check(result.lines.size() == 2 && result.lines[0].rank == 1 &&
                        result.lines[0].depth == 3 &&
                        result.lines[0].score.value == 30,
                    "the deepest bounded principal variation is retained");
        suite.check(result.lines.size() == 2 && result.lines[1].rank == 2 &&
                        result.lines[1].depth == 2 &&
                        result.lines[1].moves[0] == "d2d4",
                    "legal engine moves are retained");
    }

    {
        ScopedEnvironment mode{"ROOK_FAKE_MODE", "invalid-bestmove"};
        rook::UciAnalyser analyser{engine_path, 2s};
        suite.check_throws<std::runtime_error>(
            [&] { static_cast<void>(analyser.analyse(request(), {})); },
            "an illegal engine best move is rejected");
    }

    {
        ScopedEnvironment mode{"ROOK_FAKE_MODE", "contradictory-best"};
        rook::UciAnalyser analyser{engine_path, 2s};
        suite.check_throws<std::runtime_error>(
            [&] { static_cast<void>(analyser.analyse(request(1, 2), {})); },
            "a best move contradicting rank one is rejected");
    }

    {
        ScopedEnvironment mode{"ROOK_FAKE_MODE", "hostile-identity"};
        rook::UciAnalyser analyser{engine_path, 2s};
        suite.check_throws<std::runtime_error>(
            [&] { static_cast<void>(analyser.analyse(request(), {})); },
            "terminal controls in engine output are rejected");
    }


    {
        ScopedEnvironment mode{"ROOK_FAKE_MODE", "long-identity"};
        rook::UciAnalyser analyser{engine_path, 2s};
        suite.check_throws<std::runtime_error>(
            [&] { static_cast<void>(analyser.analyse(request(), {})); },
            "an oversized engine identity is rejected before persistence");
    }
}

void test_timeout_cleans_descendants(TestSuite& suite,
                                     const std::string& engine_path,
                                     const TemporaryDirectory& temporary) {
    const auto pid_path = temporary.file("timeout-child.pid");
    ScopedEnvironment mode{"ROOK_FAKE_MODE", "normal"};
    ScopedEnvironment delay{"ROOK_FAKE_DELAY", "5"};
    ScopedEnvironment pid_file{"ROOK_FAKE_CHILD_PID_FILE", pid_path};
    rook::UciAnalyser analyser{engine_path, 100ms};

    suite.check_throws<std::runtime_error>(
        [&] { static_cast<void>(analyser.analyse(request(), {})); },
        "a silent engine respects the analysis deadline");
    check_no_orphan(suite, wait_for_pid(pid_path),
                    "timed-out analysis cleanup");
}

void test_cancellation_cleans_descendants(TestSuite& suite,
                                          const std::string& engine_path,
                                          const TemporaryDirectory& temporary) {
    const auto pid_path = temporary.file("cancel-child.pid");
    ScopedEnvironment mode{"ROOK_FAKE_MODE", "normal"};
    ScopedEnvironment delay{"ROOK_FAKE_DELAY", "5"};
    ScopedEnvironment pid_file{"ROOK_FAKE_CHILD_PID_FILE", pid_path};
    rook::UciAnalyser analyser{engine_path, 5s};
    std::stop_source stop;
    std::optional<rook::AnalysisResult> result;
    std::exception_ptr failure;

    std::thread analysis{[&] {
        try {
            result = analyser.analyse(request(), stop.get_token());
        } catch (...) {
            failure = std::current_exception();
        }
    }};
    const auto child = wait_for_pid(pid_path);
    stop.request_stop();
    analysis.join();

    suite.check(failure == nullptr, "cancelled analysis does not report an error");
    suite.check(result.has_value() && result->cancelled,
                "direct UCI cancellation returns a cancelled result");
    check_no_orphan(suite, child, "cancelled analysis cleanup");
}

}  // namespace

int main(const int argc, char** argv) {
    TestSuite suite;
    test_scores_and_hashes(suite);
    test_worker_discards_stale_results(suite);
    test_stop_callbacks_run_outside_lock(suite);
    if (argc == 2) {
        TemporaryDirectory temporary;
        test_uci_adapter(suite, argv[1], temporary);
        test_restricted_root_search(suite, argv[1], temporary);
        test_hostile_protocol_data(suite, argv[1], temporary);
        test_timeout_cleans_descendants(suite, argv[1], temporary);
        test_cancellation_cleans_descendants(suite, argv[1], temporary);
    } else {
        suite.check(false, "usage: analyser_test PATH-TO-FAKE-UCI");
    }
    return suite.finish();
}
