#include "rook/lesson.hpp"
#include "rook/position.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

class Suite final {
  public:
    void check(const bool condition, const std::string& message) {
        ++checks_;
        if (!condition) {
            ++failures_;
            std::cerr << "not ok " << checks_ << " - " << message << '\n';
        }
    }

    [[nodiscard]] int finish() const {
        if (failures_ != 0) {
            std::cerr << failures_ << " of " << checks_ << " checks failed\n";
            return EXIT_FAILURE;
        }
        std::cout << "lesson tests passed (" << checks_ << " checks)\n";
        return EXIT_SUCCESS;
    }

  private:
    int checks_ = 0;
    int failures_ = 0;
};

int run(const char* database_path) {
    Suite suite;
    rook::LessonStore lessons;
    lessons.load_database(database_path);
    suite.check(!lessons.all().empty(),
                "a mined database yields runtime exercises");

    bool beginner = false;
    bool developing = false;
    bool strong = false;
    bool grandmaster = false;
    for (const auto& lesson : lessons.all()) {
        suite.check(lesson.id.starts_with("gm-") &&
                        lesson.revision.starts_with("rookdb-v1-") &&
                        lesson.revision.size() == 26,
                    "exercise identity derives from the database position");
        suite.check(lesson.source.find("creativecommons.org/licenses/by-sa/4.0") !=
                            std::string::npos &&
                        lesson.topics.front() == "grandmaster-data",
                    "exercise retains corpus attribution and provenance");
        suite.check(lesson.moves.empty() && lesson.checkpoints.size() == 1,
                    "each mined decision becomes one generated checkpoint");
        const auto& checkpoint = lesson.checkpoints.front();
        suite.check(checkpoint.kind == "move" &&
                        !checkpoint.accepted.empty() &&
                        checkpoint.hints.size() == 2 &&
                        checkpoint.explanation.find("ROOK Native Engine") !=
                            std::string::npos,
                    "checkpoint rubric is generated from engine and game data");
        const auto position = rook::Position::from_fen(lesson.fen);
        bool accepted_legal = true;
        for (const auto& move : checkpoint.accepted) {
            try {
                static_cast<void>(position.parse_uci(move));
            } catch (const std::exception&) {
                accepted_legal = false;
            }
        }
        suite.check(accepted_legal,
                    "every frozen accepted root is legal in its position");
        beginner = beginner || lesson.ability == rook::Ability::beginner;
        developing = developing || lesson.ability == rook::Ability::developing;
        strong = strong || lesson.ability == rook::Ability::strong;
        grandmaster = grandmaster || lesson.ability == rook::Ability::grandmaster;
    }

    suite.check(beginner && developing && strong && grandmaster,
                "data-derived exercises span all learner levels");
    suite.check(lessons.last_imported_game() != nullptr,
                "game-oriented commands retain a source-game exercise");
    suite.check(!lessons.matching(rook::Ability::grandmaster, std::nullopt,
                                  "grandmaster-data")
                     .empty(),
                "catalogue filtering recognises corpus topics");
    suite.check(lessons.best_matching(rook::Ability::beginner,
                                      rook::StudyMode::learn) != nullptr,
                "a new learner has a generated starting exercise");

    rook::Checkpoint checkpoint;
    checkpoint.refutation = "general";
    checkpoint.response_refutations.emplace("specific", "measured");
    suite.check(checkpoint.refutation_for("SPECIFIC") == "measured" &&
                    checkpoint.refutation_for("other") == "general",
                "response-specific feedback remains case-insensitive");
    return suite.finish();
}

}  // namespace

int main(const int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: lesson_test DATABASE\n";
        return EXIT_FAILURE;
    }
    try {
        return run(argv[1]);
    } catch (const std::exception& error) {
        std::cerr << "lesson test failed: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
