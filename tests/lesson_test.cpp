#include "rook/lesson.hpp"

#include <atomic>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <string_view>

#include <unistd.h>

namespace {

class TestSuite {
  public:
    void check(const bool condition, const std::string& message) {
        ++checks_;
        if (!condition) {
            ++failures_;
            std::cerr << "not ok " << checks_ << " - " << message << '\n';
        }
    }

    template <typename Function>
    void rejects(Function&& function, const std::string& message) {
        try {
            function();
            check(false, message);
        } catch (const std::exception&) {
            check(true, message);
        }
    }

    template <typename Function>
    void rejects_with(Function&& function,
                      const std::string_view fragment,
                      const std::string& message) {
        try {
            function();
            check(false, message);
        } catch (const std::exception& error) {
            check(std::string_view(error.what()).find(fragment) !=
                      std::string_view::npos,
                  message);
        } catch (...) {
            check(false, message);
        }
    }

    [[nodiscard]] int finish() const {
        if (failures_ == 0) {
            std::cout << "lesson: " << checks_ << " checks passed\n";
            return EXIT_SUCCESS;
        }
        std::cerr << "lesson: " << failures_ << " of " << checks_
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
        static std::atomic<unsigned long long> serial{0};
        path_ = std::filesystem::temp_directory_path() /
                ("rook-lesson-test." +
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

void write_file(const std::filesystem::path& path,
                const std::string_view text) {
    std::ofstream output(path, std::ios::binary);
    if (!output) {
        throw std::runtime_error("cannot write lesson test fixture");
    }
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!output) {
        throw std::runtime_error("cannot finish lesson test fixture");
    }
}

std::string lesson_text(const std::string_view source_form,
                        const std::string_view checkpoint_options = {},
                        const std::string_view version = "1") {
    return "[lesson]\nversion=" + std::string(version) +
           "\nrevision=test-lesson-r1\nauthor=ROOK tests\n"
           "reviewer=ROOK tests\nid=test-lesson\ntitle=Test lesson\n"
           "source=Test fixture\nability=beginner\nmode=learn\n"
           "topics=test\n" + std::string(source_form) +
           "\n\n[checkpoint]\nid=test-checkpoint\nskill=test.skill\n"
           "evidence=recognition\ntransfer=source\nkind=move\nply=0\n"
           "prompt=Choose a central move.\naccepted=e2e4\n"
           "refutation=Try the centre.\nexplanation=The pawn claims space.\n"
           "principle=Use the centre.\n" + std::string(checkpoint_options);
}

void expect_lesson_error(TestSuite& suite,
                         const std::string& text,
                         const std::string_view fragment,
                         const std::string& message,
                         const std::function<void(const std::filesystem::path&)>&
                             prepare = {}) {
    TemporaryDirectory directory;
    write_file(directory.path() / "test.rook", text);
    if (prepare) {
        prepare(directory.path());
    }
    suite.rejects_with(
        [&] {
            rook::LessonStore lessons;
            lessons.load_directory(directory.path());
        },
        fragment, message);
}

void test_strict_metadata(TestSuite& suite) {
    constexpr std::string_view fen =
        "fen=rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
    expect_lesson_error(suite, lesson_text(fen, {}, "2"),
                        "unsupported lesson schema version",
                        "unsupported lesson schemas are rejected");

    auto missing_revision = lesson_text(fen);
    const auto revision = missing_revision.find("revision=");
    missing_revision.erase(revision,
                           missing_revision.find('\n', revision) - revision + 1);
    expect_lesson_error(suite, missing_revision, "missing required key revision",
                        "content revision is required");

    auto missing_author = lesson_text(fen);
    const auto author = missing_author.find("author=");
    missing_author.erase(author,
                         missing_author.find('\n', author) - author + 1);
    expect_lesson_error(suite, missing_author, "missing required key author",
                        "content author is required");

    auto missing_reviewer = lesson_text(fen);
    const auto reviewer = missing_reviewer.find("reviewer=");
    missing_reviewer.erase(reviewer,
                           missing_reviewer.find('\n', reviewer) - reviewer + 1);
    expect_lesson_error(suite, missing_reviewer, "missing required key reviewer",
                        "content reviewer is required");

    expect_lesson_error(suite, lesson_text(fen, "time_limit=0\n"),
                        "time limit must be from 1 to 86400",
                        "zero time limit is rejected");
    expect_lesson_error(suite, lesson_text(fen, "time_limit=86401\n"),
                        "time limit must be from 1 to 86400",
                        "oversized time limit is rejected");
    expect_lesson_error(suite, lesson_text(fen, "engine_depth=0\n"),
                        "engine depth must be from 1 to 128",
                        "zero engine depth is rejected");
    expect_lesson_error(suite, lesson_text(fen, "engine_depth=129\n"),
                        "engine depth must be from 1 to 128",
                        "oversized engine depth is rejected");

    auto tabbed = lesson_text(fen);
    tabbed.replace(tabbed.find("Test lesson"), std::string("Test lesson").size(),
                   "Test\tlesson");
    expect_lesson_error(suite, tabbed, "control character",
                        "tab bytes are rejected from lesson text");
    auto deleted = lesson_text(fen);
    deleted.insert(deleted.find("Test lesson") + 4, 1, '\x7f');
    expect_lesson_error(suite, deleted, "control character",
                        "DEL bytes are rejected from lesson text");

    TemporaryDirectory bounded;
    write_file(bounded.path() / "test.rook",
               lesson_text(fen, "time_limit=1\nengine_depth=128\n"));
    rook::LessonStore lessons;
    lessons.load_directory(bounded.path());
    suite.check(lessons.all().front().checkpoints.front().time_limit_seconds == 1 &&
                    lessons.all().front().checkpoints.front().engine_depth == 128,
                "metadata bounds accept their documented endpoints");

    TemporaryDirectory prose;
    auto prose_lesson = lesson_text(fen);
    const auto kind = prose_lesson.find("kind=move");
    prose_lesson.replace(kind, std::string("kind=move").size(), "kind=plan");
    const auto accepted = prose_lesson.find("accepted=e2e4");
    prose_lesson.replace(accepted, std::string("accepted=e2e4").size(),
                         "accepted= improve the worst piece | prepare the e4 break ");
    write_file(prose.path() / "test.rook", prose_lesson);
    rook::LessonStore prose_lessons;
    prose_lessons.load_directory(prose.path());
    suite.check(
        prose_lessons.all().front().checkpoints.front().accepted ==
            std::vector<std::string>{"improve the worst piece",
                                     "prepare the e4 break"},
        "pipe-separated plan answers retain trimmed multiword alternatives");
}

void test_pgn_sidecars(TestSuite& suite) {
    constexpr std::string_view pgn =
        "[Event \"Test\"]\n[Result \"*\"]\n\n1. e4 e5 *\n";
    {
        TemporaryDirectory directory;
        write_file(directory.path() / "game.pgn", pgn);
        write_file(directory.path() / "test.rook", lesson_text("pgn=game.pgn"));
        rook::LessonStore lessons;
        lessons.load_directory(directory.path());
        const auto* lesson = lessons.find("test-lesson");
        suite.check(lesson != nullptr && lesson->pgn == "game.pgn" &&
                        lesson->fen ==
                            "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1" &&
                        lesson->moves ==
                            std::vector<std::string>{"e2e4", "e7e5"},
                    "PGN sidecar supplies the canonical start and main line");
        suite.check(lessons.last_imported_game() == lesson,
                    "the imported game is addressable for game:last review");
    }

    expect_lesson_error(
        suite,
        lesson_text(
            "pgn=game.pgn\n"
            "fen=rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"),
        "exactly one source form", "PGN and FEN sources cannot conflict",
        [pgn](const auto& directory) { write_file(directory / "game.pgn", pgn); });
    expect_lesson_error(suite, lesson_text("pgn=../game.pgn"),
                        "cannot leave the lesson directory",
                        "PGN sidecars cannot escape their lesson directory");
    expect_lesson_error(suite, lesson_text("pgn=/tmp/game.pgn"),
                        "normal relative .pgn path",
                        "absolute PGN sidecars are rejected");
    expect_lesson_error(suite, lesson_text("pgn=missing.pgn"),
                        "cannot inspect pgn sidecar",
                        "missing PGN sidecars are rejected");
    expect_lesson_error(
        suite, lesson_text("pgn=linked.pgn"), "cannot traverse a symlink",
        "symlinked PGN sidecars are rejected",
        [pgn](const auto& directory) {
            write_file(directory / "target.pgn", pgn);
            std::filesystem::create_symlink("target.pgn", directory / "linked.pgn");
        });
    expect_lesson_error(
        suite, lesson_text("pgn=broken.pgn"), "invalid pgn sidecar",
        "malformed PGN sidecars are rejected",
        [](const auto& directory) {
            write_file(directory / "broken.pgn", "this is not PGN\n");
        });
    expect_lesson_error(
        suite, lesson_text("pgn=large.pgn"), "exceeds 8 MiB limit",
        "oversized PGN sidecars are rejected",
        [](const auto& directory) {
            write_file(directory / "large.pgn",
                       std::string(8U * 1024U * 1024U + 1U, 'x'));
        });
}

}  // namespace

int run_tests(const int argc, char** argv) {
    TestSuite suite;
    if (argc != 3) {
        std::cerr << "usage: lesson_test LESSON-DIR INVALID-LESSON-DIR\n";
        return EXIT_FAILURE;
    }

    rook::LessonStore lessons;
    lessons.load_directory(argv[1]);
    suite.check(lessons.all().size() == 6,
                "four teaching levels and two transfer lessons are loaded");
    suite.check(lessons.all().front().id == "opening-centre" &&
                    lessons.all()[1].id == "worst-piece" &&
                    lessons.all()[2].id == "legals-mate" &&
                    lessons.all()[3].id == "central-break",
                "numbered files preserve the authored curriculum order");
    suite.check(lessons.find("opening-centre") != nullptr,
                "beginner lesson is indexed");
    suite.check(lessons.find("worst-piece") != nullptr,
                "developing lesson is indexed");
    suite.check(lessons.find("legals-mate") != nullptr,
                "strong lesson is indexed");
    suite.check(lessons.find("central-break") != nullptr,
                "grandmaster lesson is indexed");
    suite.check(lessons.find("centre-counter") != nullptr,
                "near-transfer lesson is indexed");
    suite.check(lessons.find("flank-to-centre") != nullptr,
                "far-transfer lesson is indexed");
    suite.check(lessons.find("missing") == nullptr, "unknown lesson is absent");

    const auto beginner = lessons.matching(rook::Ability::beginner,
                                           rook::StudyMode::learn);
    suite.check(beginner.size() == 1 && beginner[0]->id == "opening-centre",
                "beginner Learn material is selected");
    const auto research = lessons.matching(rook::Ability::grandmaster,
                                           rook::StudyMode::research);
    suite.check(research.size() == 1 && research[0]->id == "central-break",
                "grandmaster Research material is selected");
    suite.check(lessons.matching(rook::Ability::grandmaster, std::nullopt).size() ==
                    6,
                "grandmaster profile retains the whole curriculum");
    suite.check(lessons.matching(rook::Ability::strong, std::nullopt,
                                 "calculation").size() == 1,
                "topic filtering is deterministic");
    suite.check(rook::default_study_mode(rook::Ability::beginner) ==
                        rook::StudyMode::learn &&
                    rook::default_study_mode(rook::Ability::developing) ==
                        rook::StudyMode::train &&
                    rook::default_study_mode(rook::Ability::strong) ==
                        rook::StudyMode::compete &&
                    rook::default_study_mode(rook::Ability::grandmaster) ==
                        rook::StudyMode::research,
                "each ability maps to its vertical default mode");
    suite.check(lessons.best_matching(rook::Ability::strong, std::nullopt,
                                      "opening")
                            ->id == "flank-to-centre",
                "best matching prefers the closest eligible ability");
    suite.check(lessons.best_matching(rook::Ability::developing,
                                      rook::StudyMode::train)
                            ->id == "worst-piece",
                "authored order breaks ties within one ability");

    const auto* opening = lessons.find("opening-centre");
    suite.check(opening != nullptr && opening->version == 1,
                "content version is retained");
    suite.check(opening != nullptr && !opening->source.empty(),
                "content provenance is retained");
    suite.check(opening != nullptr && opening->revision == "opening-centre-r1" &&
                    !opening->author.empty() && !opening->reviewer.empty(),
                "structured content provenance is retained");
    suite.check(opening != nullptr && opening->checkpoints.size() == 4,
                "checkpoint narrative is retained");
    if (opening != nullptr) {
        suite.check(
            opening->checkpoints[0].refutation_for("a2a3").starts_with(
                "That pawn move"),
            "response-specific diagnosis takes precedence");
        suite.check(opening->checkpoints[0].refutation_for("h2h3") ==
                        opening->checkpoints[0].refutation,
                    "generic diagnosis remains the fallback");
    }

    const auto* imported = lessons.find("legals-mate");
    suite.check(imported != nullptr && imported->pgn == "03-legals-mate.pgn" &&
                    imported->moves.size() == 5,
                "the catalogue contains a real PGN-backed lesson");
    suite.check(lessons.last_imported_game() == imported,
                "the catalogue exposes its last imported game");

    suite.rejects(
        [&] {
            rook::LessonStore invalid;
            invalid.load_directory(argv[2]);
        },
        "invalid authored content is rejected");

    test_strict_metadata(suite);
    test_pgn_sidecars(suite);

    return suite.finish();
}

int main(const int argc, char** argv) {
    try {
        return run_tests(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "lesson test failed: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
