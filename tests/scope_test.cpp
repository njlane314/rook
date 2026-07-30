#include "rook/scope.hpp"

#include <atomic>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>

#include <unistd.h>

namespace {

class TestSuite final {
  public:
    void check(const bool condition, const std::string_view description) {
        ++checks_;
        if (condition) {
            return;
        }
        ++failures_;
        std::cerr << "not ok " << checks_ << " - " << description << '\n';
    }

    template <typename Function>
    void expect_error(Function&& function,
                      const std::string_view description) {
        try {
            std::forward<Function>(function)();
            check(false, description);
        } catch (const std::exception&) {
            check(true, description);
        } catch (...) {
            check(false, description);
        }
    }

    [[nodiscard]] int finish() const {
        if (failures_ != 0) {
            std::cerr << "scope: " << failures_ << " of " << checks_
                      << " checks failed\n";
            return EXIT_FAILURE;
        }
        std::cout << "scope: " << checks_ << " checks passed\n";
        return EXIT_SUCCESS;
    }

  private:
    int checks_ = 0;
    int failures_ = 0;
};

class TemporaryDirectory final {
  public:
    TemporaryDirectory() {
        static std::atomic<unsigned long long> serial{0};
        path_ = std::filesystem::temp_directory_path() /
                ("rook-scope-test." +
                 std::to_string(static_cast<long long>(::getpid())) + "." +
                 std::to_string(serial.fetch_add(1)));
        std::filesystem::create_directory(path_);
    }

    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept {
        return path_;
    }

  private:
    std::filesystem::path path_;
};

[[nodiscard]] std::string read_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input),
                       std::istreambuf_iterator<char>());
}

void write_fixture(const std::filesystem::path& path,
                   const std::string_view content) {
    std::ofstream output(path, std::ios::binary);
    output << content;
    if (!output) {
        throw std::runtime_error("cannot write scope test fixture");
    }
}

rook::ViewModel example_view() {
    rook::ViewModel view;
    view.has_lesson = true;
    view.position = rook::Position::initial()
                        .play_uci("e2e4")
                        .play_uci("e7e5");
    view.last_move = "e7e5";
    view.candidate_move = "g1f3";
    return view;
}

void test_protocol(TestSuite& suite) {
    const rook::ScopeSnapshotWriter writer;
    rook::ViewModel view = example_view();
    const std::string expected =
        "ROOKSCOPE\t1\n"
        "fen\trnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2\n"
        "last\te7e5\n"
        "candidate\tg1f3\n";

    suite.check(writer.serialise(view) == expected,
                "the version-one snapshot is exact and LF terminated");
    suite.check(writer.serialise(view) == writer.serialise(view),
                "identical views serialise byte-for-byte identically");

    view.last_move.reset();
    view.candidate_move.reset();
    const std::string without_moves = writer.serialise(view);
    suite.check(without_moves.ends_with("last\t-\ncandidate\t-\n"),
                "absent moves use the protocol sentinel");

    view.last_move = "e7e5\ncandidate\ta1a8";
    suite.expect_error([&] { static_cast<void>(writer.serialise(view)); },
                       "record injection in a move is rejected");
    view.last_move = "E7E5";
    suite.expect_error([&] { static_cast<void>(writer.serialise(view)); },
                       "non-canonical UCI is rejected");
}

void test_atomic_writer(TestSuite& suite) {
    const rook::ScopeSnapshotWriter writer;
    const rook::ViewModel view = example_view();
    const std::string expected = writer.serialise(view);
    TemporaryDirectory directory;

    const auto output = directory.path() / "scope with spaces.rook";
    write_fixture(output, "old incomplete snapshot");
    writer.write(view, output);
    suite.check(read_file(output) == expected,
                "output atomically replaces an existing regular file");

    bool temporary_found = false;
    for (const auto& entry :
         std::filesystem::directory_iterator(directory.path())) {
        if (entry.path().filename().string().starts_with(".rook-scope-")) {
            temporary_found = true;
        }
    }
    suite.check(!temporary_found,
                "a successful replacement leaves no temporary file");

    const auto protected_file = directory.path() / "protected.txt";
    const auto linked_output = directory.path() / "linked.rook";
    write_fixture(protected_file, "do not replace");
    std::filesystem::create_symlink(protected_file.filename(), linked_output);
    suite.expect_error([&] { writer.write(view, linked_output); },
                       "a symbolic-link output path is rejected");
    suite.check(read_file(protected_file) == "do not replace" &&
                    std::filesystem::is_symlink(
                        std::filesystem::symlink_status(linked_output)),
                "symbolic-link rejection preserves its target and entry");

    suite.expect_error([&] { writer.write(view, directory.path()); },
                       "a directory cannot be used as an output filename");
    suite.expect_error(
        [&] { writer.write(view, directory.path() / "missing" / "scope.rook"); },
        "the writer does not create an unrequested parent path");
    suite.expect_error([&] { writer.write(view, {}); },
                       "an empty output path is rejected");
}

}  // namespace

int main() {
    TestSuite suite;
    test_protocol(suite);
    test_atomic_writer(suite);
    return suite.finish();
}
