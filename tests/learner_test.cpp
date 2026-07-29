#include "rook/learner.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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
                      const std::string_view fragment,
                      const std::string_view description) {
        try {
            std::forward<Function>(function)();
            check(false, description);
        } catch (const std::exception& error) {
            check(std::string_view(error.what()).find(fragment) !=
                      std::string_view::npos,
                  description);
        } catch (...) {
            check(false, description);
        }
    }

    [[nodiscard]] int finish() const {
        if (failures_ != 0) {
            std::cerr << failures_ << " of " << checks_ << " checks failed\n";
            return 1;
        }
        std::cout << "learner tests passed (" << checks_ << " checks)\n";
        return 0;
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
                ("rook-learner-test." +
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
    if (!input) {
        throw std::runtime_error("cannot read test file " + path.string());
    }
    return {std::istreambuf_iterator<char>(input),
            std::istreambuf_iterator<char>()};
}

void write_file(const std::filesystem::path& path,
                const std::string_view text,
                const std::ios::openmode mode = std::ios::trunc) {
    std::ofstream output(path, std::ios::binary | mode);
    if (!output) {
        throw std::runtime_error("cannot write test file " + path.string());
    }
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!output) {
        throw std::runtime_error("cannot finish test file " + path.string());
    }
}

[[nodiscard]] std::size_t count_lines(const std::string_view text) {
    return static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n'));
}

rook::Attempt attempt_for(const std::string& skill,
                          const rook::EvidenceKind evidence,
                          const bool success,
                          const std::int64_t at_unix) {
    rook::Attempt attempt;
    attempt.at_unix = at_unix;
    attempt.lesson = "lesson";
    attempt.checkpoint = "checkpoint";
    attempt.content_revision = "lesson-r1";
    attempt.skill = skill;
    attempt.evidence = evidence;
    attempt.response = success ? "correct" : "incorrect";
    attempt.success = success;
    return attempt;
}

void test_separate_evidence_and_context(TestSuite& suite) {
    constexpr std::int64_t now = 1'000'000;
    rook::LearnerModel learner({}, [] { return now; });

    rook::Attempt calculation =
        attempt_for("tactics.fork", rook::EvidenceKind::calculation, true, 0);
    calculation.transfer = rook::TransferDistance::near;
    calculation.response = "e4e5 \"forcing\" then e5f6 £";
    calculation.hints = 2;
    calculation.elapsed_milliseconds = 4'321;
    calculation.confidence = 88;
    learner.record_attempt(calculation);

    suite.check(learner.attempts().size() == 1,
                "attempt history retains a committed response");
    suite.check(learner.attempts().front().at_unix == now,
                "the injected clock supplies a missing timestamp");
    suite.check(learner.attempts().front().response == calculation.response,
                "attempt history retains response text exactly");
    suite.check(learner.attempts().front().transfer ==
                    rook::TransferDistance::near,
                "attempt history retains transfer distance");
    suite.check(learner.attempts().front().hints == 2,
                "attempt history retains hint context");
    suite.check(learner.attempts().front().elapsed_milliseconds == 4'321,
                "attempt history retains elapsed context");
    suite.check(learner.attempts().front().confidence == 88,
                "attempt history retains confidence context");

    const rook::SkillState* state = learner.skill("tactics.fork");
    suite.check(state != nullptr, "recording creates a skill state");
    if (state != nullptr) {
        const auto& dimension =
            state->dimension(rook::EvidenceKind::calculation);
        suite.check(dimension.attempts == 1 && dimension.successes == 1,
                    "calculation evidence has independent counters");
        suite.check(dimension.hinted_successes == 1,
                    "hinted success is retained in its evidence dimension");
        suite.check(dimension.total_elapsed_milliseconds == 4'321,
                    "elapsed time is accumulated per evidence dimension");
        suite.check(dimension.average_confidence() == 88.0,
                    "confidence is accumulated per evidence dimension");
        suite.check(dimension.strength_per_mille > 0,
                    "success adds bounded evidence strength");
        suite.check(state->dimension(rook::EvidenceKind::recognition).attempts ==
                        0,
                    "recognition is not conflated with calculation");
        suite.check(state->dimension(rook::EvidenceKind::explanation).attempts ==
                        0,
                    "explanation is not conflated with calculation");
        suite.check(state->dimension(rook::EvidenceKind::execution).attempts == 0,
                    "execution is not conflated with calculation");
        suite.check(state->dimension(rook::EvidenceKind::transfer).attempts == 0,
                    "transfer is not inferred merely from context distance");
        suite.check(state->dimension(rook::EvidenceKind::retention).attempts == 0,
                    "delayed retention remains an independent dimension");
        suite.check(state->overall_score() > 0.0 &&
                        state->overall_score() < dimension.strength(),
                    "overall score is derived from all six dimensions");
    }

    rook::Attempt failure =
        attempt_for("tactics.fork", rook::EvidenceKind::calculation, false, now);
    failure.confidence = 95;
    learner.record_attempt(failure);
    state = learner.skill("tactics.fork");
    suite.check(state != nullptr &&
                    state->dimension(rook::EvidenceKind::calculation)
                            .overconfident_failures == 1,
                "high-confidence failure is retained as calibration evidence");

    rook::Attempt bounded =
        attempt_for("endgame.tempo", rook::EvidenceKind::execution, true, now);
    bounded.hints = std::numeric_limits<std::uint64_t>::max();
    bounded.elapsed_milliseconds = std::numeric_limits<std::uint64_t>::max();
    learner.record_attempt(bounded);
    suite.check(learner.attempts().back().hints == 1'000'000,
                "hint input is clamped before arithmetic");
    suite.check(learner.attempts().back().elapsed_milliseconds == 2'678'400'000ULL,
                "elapsed input is clamped before arithmetic");

    rook::Attempt invalid = calculation;
    invalid.confidence = 101;
    suite.expect_error([&] { learner.record_attempt(invalid); }, "confidence",
                       "confidence outside 0..100 is rejected");
    invalid = calculation;
    invalid.skill.clear();
    suite.expect_error([&] { learner.record_attempt(invalid); }, "skill",
                       "an attempt requires a skill identifier");
    invalid = calculation;
    invalid.content_revision.clear();
    suite.expect_error([&] { learner.record_attempt(invalid); },
                       "content revision",
                       "an attempt requires an immutable content revision");
    invalid = calculation;
    invalid.response = "e4e5\x1b[31m";
    suite.expect_error([&] { learner.record_attempt(invalid); },
                       "control byte",
                       "decoded control bytes are rejected from learner text");
    invalid.response = std::string("e4") + static_cast<char>(0x7f);
    suite.expect_error([&] { learner.record_attempt(invalid); },
                       "control byte",
                       "DEL is rejected from learner text");

    learner.record_remember("lesson", "checkpoint", "tactics.fork",
                            "lesson-r1");
    suite.check(learner.decision_traces().size() == 1 &&
                    learner.decision_traces().front().kind == "remember" &&
                    learner.decision_traces().front().evidence ==
                        rook::EvidenceKind::retention,
                "remembering records intent without fabricating a success");
}

void test_all_evidence_dimensions(TestSuite& suite) {
    rook::LearnerModel learner({}, [] { return 10'000; });
    constexpr std::array<rook::EvidenceKind, rook::evidence_dimension_count>
        dimensions = {
            rook::EvidenceKind::recognition,
            rook::EvidenceKind::explanation,
            rook::EvidenceKind::calculation,
            rook::EvidenceKind::execution,
            rook::EvidenceKind::transfer,
            rook::EvidenceKind::retention,
        };
    for (std::size_t index = 0; index < dimensions.size(); ++index) {
        auto attempt = attempt_for("complete.skill", dimensions[index], true,
                                   10'000 + static_cast<std::int64_t>(index));
        if (dimensions[index] == rook::EvidenceKind::transfer) {
            attempt.transfer = rook::TransferDistance::far;
        }
        learner.record_attempt(std::move(attempt));
    }
    const auto* state = learner.skill("complete.skill");
    suite.check(state != nullptr, "six-dimensional evidence creates one skill");
    if (state != nullptr) {
        for (const auto kind : dimensions) {
            suite.check(state->dimension(kind).attempts == 1,
                        "each evidence dimension is recorded independently");
        }
        suite.check(state->review.reviews == 0,
                    "an immediate retention-labelled attempt is not delayed review");
        suite.check(state->review.last_review_unix == 0,
                    "early repetition cannot fabricate a review time");
    }
}

void test_context_changes_evidence_and_spacing(TestSuite& suite) {
    rook::LearnerModel learner({}, [] { return 100; });

    auto plain = attempt_for("plain", rook::EvidenceKind::calculation, true, 100);
    plain.confidence = 50;
    learner.record_attempt(plain);

    auto assisted = attempt_for("assisted", rook::EvidenceKind::calculation,
                                true, 100);
    assisted.confidence = 50;
    assisted.retry_assisted = true;
    assisted.timed_out = true;
    learner.record_attempt(assisted);

    auto far = attempt_for("far", rook::EvidenceKind::calculation, true, 100);
    far.confidence = 100;
    far.transfer = rook::TransferDistance::far;
    learner.record_attempt(far);

    const auto* plain_state = learner.skill("plain");
    const auto* assisted_state = learner.skill("assisted");
    const auto* far_state = learner.skill("far");
    suite.check(plain_state != nullptr && assisted_state != nullptr &&
                    far_state != nullptr &&
                    far_state->dimension(rook::EvidenceKind::calculation)
                            .strength_per_mille >
                        plain_state->dimension(rook::EvidenceKind::calculation)
                            .strength_per_mille &&
                    plain_state->dimension(rook::EvidenceKind::calculation)
                            .strength_per_mille >
                        assisted_state->dimension(rook::EvidenceKind::calculation)
                            .strength_per_mille,
                "confidence, distance, retry, and timing alter evidence gain");
    suite.check(assisted_state != nullptr &&
                    assisted_state->dimension(rook::EvidenceKind::calculation)
                            .hinted_successes == 0 &&
                    learner.attempts()[1].retry_assisted &&
                    learner.attempts()[1].timed_out,
                "retry and timing remain distinct from authored hints");
    suite.check(plain_state != nullptr && assisted_state != nullptr &&
                    plain_state->review.interval_days == 3 &&
                    assisted_state->review.interval_days == 1,
                "timing and retry assistance shorten initial spacing");

    rook::LearnerModel spacing({}, [] { return 100; });
    spacing.record_attempt(
        attempt_for("repeat", rook::EvidenceKind::recognition, true, 100));
    const auto original_due = spacing.skill("repeat")->review.due_unix;
    for (std::int64_t time = 101; time < 111; ++time) {
        spacing.record_attempt(
            attempt_for("repeat", rook::EvidenceKind::recognition, true, time));
    }
    suite.check(spacing.skill("repeat")->review.interval_days == 3 &&
                    spacing.skill("repeat")->review.due_unix == original_due,
                "immediate source repetition cannot postpone delayed review");

    auto delayed =
        attempt_for("repeat", rook::EvidenceKind::retention, true, original_due);
    spacing.record_attempt(delayed);
    suite.check(spacing.skill("repeat")->review.reviews == 1 &&
                    spacing.skill("repeat")->review.interval_days == 6,
                "a due retention success extends the spacing interval");

    rook::LearnerModel low_failure({}, [] { return 100; });
    rook::LearnerModel high_failure({}, [] { return 100; });
    low_failure.record_attempt(
        attempt_for("calibration", rook::EvidenceKind::execution, true, 100));
    high_failure.record_attempt(
        attempt_for("calibration", rook::EvidenceKind::execution, true, 100));
    auto low =
        attempt_for("calibration", rook::EvidenceKind::execution, false, 101);
    low.confidence = 20;
    low_failure.record_attempt(low);
    auto high = low;
    high.confidence = 90;
    high_failure.record_attempt(high);
    suite.check(
        high_failure
                .skill("calibration")
                ->dimension(rook::EvidenceKind::execution)
                .strength_per_mille <
            low_failure
                .skill("calibration")
                ->dimension(rook::EvidenceKind::execution)
                .strength_per_mille,
        "overconfident failure carries a larger calibration correction");
}

void test_canonical_replay_and_projection(TestSuite& suite) {
    TemporaryDirectory directory;
    const auto projection = directory.path() / "progress.tsv";
    constexpr std::int64_t now = 2'000'000;

    rook::Attempt expected_attempt;
    rook::DecisionTrace expected_trace;
    std::string original_projection;
    {
        rook::LearnerModel learner(projection, [] { return now; });
        learner.set_ability(rook::Ability::strong);
        learner.set_ability(rook::Ability::grandmaster);

        expected_attempt = attempt_for("opening.centre",
                                       rook::EvidenceKind::recognition, true, now);
        expected_attempt.response = "e2e4 \"centre\" next £";
        expected_attempt.hints = 1;
        expected_attempt.retry_assisted = true;
        expected_attempt.timed_out = true;
        expected_attempt.elapsed_milliseconds = 1'250;
        expected_attempt.confidence = 73;
        learner.record_attempt(expected_attempt);

        expected_trace.at_unix = now;
        expected_trace.kind = "candidate";
        expected_trace.lesson = "opening-centre";
        expected_trace.checkpoint = "claim-space";
        expected_trace.content_revision = "opening-centre-r1";
        expected_trace.skill = "opening.centre";
        expected_trace.evidence = rook::EvidenceKind::explanation;
        expected_trace.transfer = rook::TransferDistance::near;
        expected_trace.response = "d2d4 because \\ pressure continues";
        expected_trace.hints = 1;
        expected_trace.elapsed_milliseconds = 800;
        expected_trace.confidence = 61;
        learner.record_trace(expected_trace);

        rook::SessionBookmark bookmark;
        bookmark.name = "current";
        bookmark.values = {{"checkpoint", "claim-space"},
                           {"lesson", "opening-centre"},
                           {"note", "quote=\"yes\" next £"},
                           {"phase", "commit"}};
        learner.save_bookmark(bookmark);

        rook::SessionBookmark disposable;
        disposable.name = "scratch";
        disposable.values = {{"opaque", "value"}};
        learner.save_bookmark(disposable);
        learner.clear_bookmark("scratch");

        suite.check(learner.ability_profile().ability ==
                        rook::Ability::grandmaster,
                    "ability profile retains the selected track");
        suite.check(learner.ability_profile().revision == 2,
                    "ability profile revisions are event-derived");
        suite.check(learner.bookmark("current").has_value(),
                    "generic bookmark is available in memory");
        suite.check(!learner.bookmark("scratch").has_value(),
                    "bookmark clear is reflected in memory");
        original_projection = read_file(projection);
    }

    const auto events = projection.string() + ".events.jsonl";
    const std::string log = read_file(events);
    suite.check(count_lines(log) == 7,
                "each mutation is one append-only JSONL event");
    suite.check(log.find("\"v\":4") != std::string::npos,
                "canonical events carry an explicit schema version");
    suite.check(log.find("\"content_revision\":\"opening-centre-r1\"") !=
                    std::string::npos,
                "canonical events retain the immutable content revision");
    suite.check(log.find("\\\"centre\\\"") != std::string::npos &&
                    log.find("\\\\ pressure") != std::string::npos &&
                    log.find("£") != std::string::npos,
                "canonical JSON escapes punctuation and preserves UTF-8 text");
    suite.check(original_projection.find("recognition") != std::string::npos &&
                    original_projection.find("explanation") != std::string::npos &&
                    original_projection.find("calculation") != std::string::npos &&
                    original_projection.find("execution") != std::string::npos &&
                    original_projection.find("transfer") != std::string::npos &&
                    original_projection.find("retention") != std::string::npos,
                "projection prints all six evidence dimensions");
    suite.check(original_projection.find("grandmaster") != std::string::npos,
                "projection is human-readable and includes ability");

    write_file(projection, "this projection is deliberately corrupt\n");
    rook::LearnerModel replayed(projection, [] { return now; });
    suite.check(replayed.attempts() == std::vector<rook::Attempt>{expected_attempt},
                "attempts rebuild solely from canonical events");
    suite.check(replayed.decision_traces() ==
                    std::vector<rook::DecisionTrace>{expected_trace},
                "decision traces rebuild solely from canonical events");
    suite.check(replayed.ability_profile().ability ==
                    rook::Ability::grandmaster &&
                    replayed.ability_profile().revision == 2,
                "ability profile rebuilds from events");
    const auto bookmark = replayed.bookmark("current");
    suite.check(bookmark.has_value() &&
                    bookmark->values.at("phase") == "commit" &&
                    bookmark->values.at("note") == "quote=\"yes\" next £",
                "generic session bookmark rebuilds without UI dependencies");
    suite.check(!replayed.bookmark("scratch").has_value(),
                "bookmark removal rebuilds from events");
    suite.check(read_file(projection) == original_projection,
                "projection rebuild is byte-deterministic");

    bool temporary_found = false;
    for (const auto& entry : std::filesystem::directory_iterator(directory.path())) {
        if (entry.path().filename().string().find(".tmp.") !=
            std::string::npos) {
            temporary_found = true;
        }
    }
    suite.check(!temporary_found,
                "atomic projection replacement leaves no temporary file");
}

void test_pristine_state_is_lazy(TestSuite& suite) {
    TemporaryDirectory directory;
    const auto projection = directory.path() / "progress.tsv";
    const auto events = std::filesystem::path(projection.string() +
                                              ".events.jsonl");
    rook::LearnerModel learner(projection, [] { return 2'500'000; });
    suite.check(!std::filesystem::exists(projection) &&
                    !std::filesystem::exists(events),
                "opening pristine state does not create files");

    learner.record_attempt(
        attempt_for("opening.centre", rook::EvidenceKind::recognition, true, 0));
    suite.check(std::filesystem::is_regular_file(projection) &&
                    std::filesystem::is_regular_file(events),
                "the first learner event creates canonical state and projection");
}

void test_truncated_tail_recovery(TestSuite& suite) {
    TemporaryDirectory directory;
    const auto projection = directory.path() / "progress.tsv";
    const auto events = std::filesystem::path(projection.string() +
                                              ".events.jsonl");
    constexpr std::int64_t now = 3'000'000;

    {
        rook::LearnerModel learner(projection, [] { return now; });
        learner.record_attempt(attempt_for("skill", rook::EvidenceKind::execution,
                                           true, now));
    }
    const std::string complete = read_file(events);
    write_file(events, R"({"v":2,"seq":2,"at":3000000)", std::ios::app);

    {
        rook::LearnerModel recovered(projection, [] { return now; });
        suite.check(recovered.attempts().size() == 1,
                    "one truncated final JSONL record is ignored");
        suite.check(read_file(events) == complete,
                    "truncated tail is removed before the next append");
        rook::DecisionTrace trace;
        trace.kind = "line";
        trace.lesson = "lesson";
        trace.checkpoint = "checkpoint";
        trace.content_revision = "lesson-r1";
        trace.skill = "skill";
        trace.response = "e2e4 e7e5";
        recovered.record_trace(trace);
    }
    rook::LearnerModel replayed(projection, [] { return now; });
    suite.check(replayed.attempts().size() == 1 &&
                    replayed.decision_traces().size() == 1,
                "recording continues with contiguous sequence after recovery");
    suite.check(count_lines(read_file(events)) == 2,
                "recovered log contains only complete records");
}

void test_corrupt_log_rejection(TestSuite& suite) {
    constexpr std::int64_t now = 4'000'000;
    {
        TemporaryDirectory directory;
        const auto projection = directory.path() / "progress.tsv";
        const auto events = std::filesystem::path(projection.string() +
                                                  ".events.jsonl");
        {
            rook::LearnerModel learner(projection, [] { return now; });
            learner.set_ability(rook::Ability::strong);
        }
        write_file(events, "not-json\n{}\n", std::ios::app);
        suite.expect_error(
            [&] {
                rook::LearnerModel corrupt(projection, [] { return now; });
                static_cast<void>(corrupt);
            },
            ":2:", "a corrupt interior JSONL record is rejected with its line");
    }
    {
        TemporaryDirectory directory;
        const auto projection = directory.path() / "progress.tsv";
        const auto events = std::filesystem::path(projection.string() +
                                                  ".events.jsonl");
        write_file(events,
                   "{\"v\":9,\"seq\":1,\"at\":1,\"kind\":\"ability\","
                   "\"ability\":\"strong\"}\n");
        suite.expect_error(
            [&] {
                rook::LearnerModel unsupported(projection, [] { return now; });
                static_cast<void>(unsupported);
            },
            "version", "an unsupported canonical event version is rejected");
    }
    {
        TemporaryDirectory directory;
        const auto projection = directory.path() / "progress.tsv";
        const auto events = std::filesystem::path(projection.string() +
                                                  ".events.jsonl");
        write_file(events,
                   "{\"v\":2,\"seq\":2,\"at\":1,\"kind\":\"ability\","
                   "\"ability\":\"strong\"}\n");
        suite.expect_error(
            [&] {
                rook::LearnerModel gap(projection, [] { return now; });
                static_cast<void>(gap);
            },
            "contiguous", "non-contiguous event sequence is rejected");
    }
    {
        TemporaryDirectory directory;
        const auto projection = directory.path() / "progress.tsv";
        const auto events = std::filesystem::path(projection.string() +
                                                  ".events.jsonl");
        write_file(events,
                   "{\"v\":3,\"seq\":1,\"at\":1,\"kind\":\"bookmark\","
                   "\"name\":\"current\",\"fields\":{"
                   "\"candidate\":\"\\u001b[31m\"}}\n");
        suite.expect_error(
            [&] {
                rook::LearnerModel hostile(projection, [] { return now; });
                static_cast<void>(hostile);
            },
            "control byte",
            "a bookmark control byte is rejected after JSON decoding");
    }
    {
        TemporaryDirectory directory;
        const auto projection = directory.path() / "progress.tsv";
        const auto events = std::filesystem::path(projection.string() +
                                                  ".events.jsonl");
        write_file(events,
                   "{\"v\":4,\"seq\":1,\"at\":1,\"kind\":\"ability\","
                   "\"ability\":\"\\u001b[2J\"}\n");
        try {
            rook::LearnerModel hostile(projection, [] { return now; });
            static_cast<void>(hostile);
            suite.check(false, "a hostile enum value is rejected");
        } catch (const std::exception& error) {
            const std::string message = error.what();
            suite.check(message.find("unknown ability") != std::string::npos &&
                            message.find('\x1b') == std::string::npos,
                        "decoded hostile enum data is not replayed in diagnostics");
        }
    }
    {
        TemporaryDirectory directory;
        const auto projection = directory.path() / "progress.tsv";
        const auto events = std::filesystem::path(projection.string() +
                                                  ".events.jsonl");
        write_file(events, "");
        std::filesystem::resize_file(events,
                                     256ULL * 1'024ULL * 1'024ULL + 1ULL);
        suite.expect_error(
            [&] {
                rook::LearnerModel oversized(projection, [] { return now; });
                static_cast<void>(oversized);
            },
            "256 MiB", "an oversized sparse event log is rejected before reading");
    }
    {
        TemporaryDirectory directory;
        const auto projection = directory.path() / "progress.tsv";
        const auto events = std::filesystem::path(projection.string() +
                                                  ".events.jsonl");
        const auto protected_file = directory.path() / "protected.txt";
        write_file(protected_file, "must-not-be-truncated");
        std::filesystem::create_hard_link(protected_file, events);
        suite.expect_error(
            [&] {
                rook::LearnerModel linked(projection, [] { return now; });
                static_cast<void>(linked);
            },
            "hard-linked", "a hard-linked canonical event file is rejected");
        suite.check(read_file(protected_file) == "must-not-be-truncated",
                    "hard-link rejection happens before incomplete-tail repair");
    }
}

void test_symlinked_parent_directory(TestSuite& suite) {
    TemporaryDirectory directory;
    const auto actual = directory.path() / "actual";
    const auto linked = directory.path() / "linked";
    std::filesystem::create_directory(actual);
    std::filesystem::create_directory_symlink(actual, linked);

    const auto projection = linked / "progress.tsv";
    rook::LearnerModel learner(projection, [] { return 30; });
    learner.set_ability(rook::Ability::developing);
    suite.check(std::filesystem::is_regular_file(projection) &&
                    std::filesystem::is_regular_file(
                        projection.string() + ".events.jsonl"),
                "durable state writes work below a symlinked parent directory");
}

void test_read_only_replay(TestSuite& suite) {
    TemporaryDirectory directory;
    const auto projection = directory.path() / "progress.tsv";
    const auto events = std::filesystem::path(projection.string() +
                                              ".events.jsonl");
    {
        rook::LearnerModel writer(projection, [] { return 20; });
        writer.record_attempt(
            attempt_for("read-only", rook::EvidenceKind::retention, true, 20));
    }
    std::filesystem::permissions(
        projection, std::filesystem::perms::owner_read,
        std::filesystem::perm_options::replace);
    std::filesystem::permissions(
        events, std::filesystem::perms::owner_read,
        std::filesystem::perm_options::replace);
    rook::LearnerModel reader(projection, [] { return 20; });
    suite.check(reader.attempts().size() == 1 &&
                    reader.skill("read-only") != nullptr,
                "complete canonical state replays from read-only media");
    std::filesystem::permissions(
        projection,
        std::filesystem::perms::owner_read |
            std::filesystem::perms::owner_write,
        std::filesystem::perm_options::replace);
    std::filesystem::permissions(
        events,
        std::filesystem::perms::owner_read |
            std::filesystem::perms::owner_write,
        std::filesystem::perm_options::replace);
}

void test_legacy_event_revision(TestSuite& suite) {
    TemporaryDirectory directory;
    const auto projection = directory.path() / "progress.tsv";
    const auto events = std::filesystem::path(projection.string() +
                                              ".events.jsonl");
    write_file(
        events,
        "{\"v\":2,\"seq\":1,\"at\":1,\"kind\":\"attempt\","
        "\"lesson\":\"lesson\",\"checkpoint\":\"checkpoint\","
        "\"skill\":\"skill\",\"evidence\":\"recognition\","
        "\"transfer\":\"source\",\"response\":\"e2e4\","
        "\"success\":true,\"hints\":0,\"elapsed_ms\":0,"
        "\"confidence\":-1}\n");

    rook::LearnerModel learner(projection, [] { return 10; });
    suite.check(learner.attempts().size() == 1 &&
                    learner.attempts().front().content_revision == "legacy-v2",
                "legacy v2 evidence receives an explicit legacy revision");
    learner.record_attempt(
        attempt_for("new-skill", rook::EvidenceKind::recognition, true, 10));
    suite.check(read_file(events).find("\"v\":4") != std::string::npos,
                "new evidence appended to a legacy log uses schema v4");
}

void test_v3_event_compatibility(TestSuite& suite) {
    TemporaryDirectory directory;
    const auto projection = directory.path() / "progress.tsv";
    const auto events = std::filesystem::path(projection.string() +
                                              ".events.jsonl");
    write_file(
        events,
        "{\"v\":3,\"seq\":1,\"at\":1,\"kind\":\"attempt\","
        "\"lesson\":\"lesson\",\"checkpoint\":\"checkpoint\","
        "\"content_revision\":\"lesson-r3\",\"skill\":\"skill\","
        "\"evidence\":\"recognition\",\"transfer\":\"source\","
        "\"response\":\"e2e4\",\"success\":true,\"hints\":0,"
        "\"elapsed_ms\":0,\"confidence\":-1}\n");

    rook::LearnerModel learner(projection, [] { return 10; });
    suite.check(learner.attempts().size() == 1 &&
                    learner.attempts().front().content_revision ==
                        "lesson-r3" &&
                    !learner.attempts().front().retry_assisted &&
                    !learner.attempts().front().timed_out,
                "schema v3 evidence retains its revision with new flags unset");
}

void test_review_ordering_and_overflow(TestSuite& suite) {
    constexpr std::int64_t base = 100;
    rook::LearnerModel learner({}, [] { return 300'000; });
    learner.record_attempt(
        attempt_for("zeta", rook::EvidenceKind::recognition, false, base));
    learner.record_attempt(
        attempt_for("alpha", rook::EvidenceKind::recognition, false, base));
    learner.record_attempt(
        attempt_for("beta", rook::EvidenceKind::recognition, true, base));

    const auto queue = learner.review_queue(300'000);
    suite.check(queue.size() == 3, "review queue contains every known skill");
    suite.check(queue[0].skill == "alpha" && queue[1].skill == "zeta" &&
                    queue[2].skill == "beta",
                "due ordering is time, weakness, then lexical skill");
    suite.check(std::all_of(queue.begin(), queue.end(),
                            [](const rook::ReviewItem& item) { return item.due; }),
                "review items expose deterministic due status");
    const auto weak = learner.weak_skills();
    suite.check(weak[0].skill == "alpha" && weak[1].skill == "zeta" &&
                    weak[2].skill == "beta",
                "weak ordering is score, dimension weakness, then skill");
    suite.check(learner.due_reviews(86'499).empty(),
                "due review filtering excludes future work");
    suite.check(learner.due_reviews(86'500).size() == 2,
                "due review filtering includes the exact due instant");

    rook::ReviewMetadata review;
    suite.check(learner.due_description(review, 100) == "new",
                "unscheduled review is described as new");
    review.due_unix = 100;
    suite.check(learner.due_description(review, 100) == "due",
                "review due now is described as due");
    review.due_unix = 7'300;
    suite.check(learner.due_description(review, 100) == "in 2h",
                "short future interval is rounded to hours");
    review.due_unix = 100 + 25 * 3'600;
    suite.check(learner.due_description(review, 100) == "in 2d",
                "long future interval is rounded to days");

    rook::LearnerModel near_limit({}, [] { return 1; });
    auto bounded = attempt_for("overflow", rook::EvidenceKind::retention, true,
                               std::numeric_limits<std::int64_t>::max() - 10);
    near_limit.record_attempt(bounded);
    const auto* state = near_limit.skill("overflow");
    suite.check(state != nullptr &&
                    state->review.due_unix ==
                        std::numeric_limits<std::int64_t>::max(),
                "review timestamp arithmetic clamps instead of overflowing");
}

void test_stale_writer_detection(TestSuite& suite) {
    TemporaryDirectory directory;
    const auto projection = directory.path() / "progress.tsv";
    constexpr std::int64_t now = 5'000'000;
    rook::LearnerModel first(projection, [] { return now; });
    rook::LearnerModel stale(projection, [] { return now; });
    first.record_attempt(
        attempt_for("skill", rook::EvidenceKind::recognition, true, now));
    suite.expect_error(
        [&] {
            stale.record_attempt(
                attempt_for("other", rook::EvidenceKind::recognition, true, now));
        },
        "changed", "a stale process cannot append a duplicate sequence");

    rook::LearnerModel reopened(projection, [] { return now; });
    suite.check(reopened.attempts().size() == 1 &&
                    reopened.skill("other") == nullptr,
                "stale-writer rejection leaves canonical events intact");
}

}  // namespace

int run_tests() {
    TestSuite suite;
    test_separate_evidence_and_context(suite);
    test_all_evidence_dimensions(suite);
    test_context_changes_evidence_and_spacing(suite);
    test_canonical_replay_and_projection(suite);
    test_pristine_state_is_lazy(suite);
    test_truncated_tail_recovery(suite);
    test_corrupt_log_rejection(suite);
    test_symlinked_parent_directory(suite);
    test_legacy_event_revision(suite);
    test_v3_event_compatibility(suite);
    test_read_only_replay(suite);
    test_review_ordering_and_overflow(suite);
    test_stale_writer_detection(suite);
    return suite.finish();
}

int main() {
    try {
        return run_tests();
    } catch (const std::exception& error) {
        std::cerr << "learner test failed: " << error.what() << '\n';
        return 1;
    }
}
