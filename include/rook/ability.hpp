#pragma once

#include <optional>
#include <string_view>

namespace rook {

enum class Ability {
    beginner,
    developing,
    strong,
    grandmaster,
};

enum class StudyMode {
    learn,
    train,
    compete,
    research,
};

[[nodiscard]] std::optional<Ability> parse_ability(std::string_view text);
[[nodiscard]] std::string_view ability_name(Ability ability) noexcept;
[[nodiscard]] std::string_view ability_description(Ability ability) noexcept;
[[nodiscard]] int ability_rank(Ability ability) noexcept;

[[nodiscard]] std::optional<StudyMode> parse_study_mode(std::string_view text);
[[nodiscard]] std::string_view study_mode_name(StudyMode mode) noexcept;
[[nodiscard]] StudyMode default_study_mode(Ability ability) noexcept;

struct TeachingPolicy {
    Ability ability = Ability::developing;
    int default_engine_depth = 14;
    int default_multi_pv = 2;
    bool suggest_next_command = true;
    bool show_calculation_prompts = false;

    [[nodiscard]] static TeachingPolicy for_ability(Ability ability) noexcept;
};

}  // namespace rook
