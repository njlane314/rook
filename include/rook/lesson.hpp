#pragma once

#include "rook/ability.hpp"
#include "rook/evidence.hpp"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rook {

struct Checkpoint {
    std::string id;
    std::string skill;
    EvidenceKind evidence = EvidenceKind::recognition;
    TransferDistance transfer = TransferDistance::source;
    std::string kind;
    std::size_t ply = 0;
    std::string prompt;
    std::string context;
    std::vector<std::string> accepted;
    std::vector<std::string> hints;
    std::string refutation;
    std::map<std::string, std::string> response_refutations;
    std::string explanation;
    std::string principle;
    unsigned time_limit_seconds = 0;
    int engine_depth = 0;

    [[nodiscard]] std::string refutation_for(std::string_view response) const;
};

struct Lesson {
    unsigned version = 1;
    std::string revision;
    std::string author;
    std::string reviewer;
    std::string id;
    std::string title;
    std::string subtitle;
    std::string source;
    std::string pgn;
    Ability ability = Ability::developing;
    StudyMode mode = StudyMode::learn;
    std::vector<std::string> topics;
    std::string fen;
    std::vector<std::string> moves;
    std::vector<Checkpoint> checkpoints;
};

class LessonStore {
  public:
    void load_directory(const std::filesystem::path& directory);

    [[nodiscard]] const Lesson* find(std::string_view id) const;
    [[nodiscard]] const Lesson* last_imported_game() const noexcept;
    [[nodiscard]] const std::vector<Lesson>& all() const noexcept;
    [[nodiscard]] std::vector<const Lesson*> matching(
        std::optional<Ability> ability,
        std::optional<StudyMode> mode,
        std::string_view topic = {}) const;
    [[nodiscard]] const Lesson* best_matching(
        Ability maximum_ability,
        std::optional<StudyMode> mode,
        std::string_view topic = {}) const noexcept;

  private:
    std::vector<Lesson> lessons_;
};

}  // namespace rook
