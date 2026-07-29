#include "rook/ability.hpp"

#include <algorithm>
#include <cctype>
#include <string>

namespace rook {

namespace {

std::string lower_case(std::string_view text) {
    std::string result{text};
    std::transform(result.begin(), result.end(), result.begin(), [](const char ch) {
        return static_cast<char>(
            std::tolower(static_cast<unsigned char>(ch)));
    });
    return result;
}

}  // namespace

std::optional<Ability> parse_ability(const std::string_view text) {
    const auto name = lower_case(text);
    if (name == "beginner" || name == "novice") {
        return Ability::beginner;
    }
    if (name == "developing" || name == "club") {
        return Ability::developing;
    }
    if (name == "strong" || name == "advanced") {
        return Ability::strong;
    }
    if (name == "grandmaster" || name == "gm" || name == "master") {
        return Ability::grandmaster;
    }
    return std::nullopt;
}

std::string_view ability_name(const Ability ability) noexcept {
    switch (ability) {
        case Ability::beginner:
            return "beginner";
        case Ability::developing:
            return "developing";
        case Ability::strong:
            return "strong";
        case Ability::grandmaster:
            return "grandmaster";
    }
    return "developing";
}

std::string_view ability_description(const Ability ability) noexcept {
    switch (ability) {
        case Ability::beginner:
            return "one decision at a time, with concrete board cues";
        case Ability::developing:
            return "plans, candidate moves, and concise explanations";
        case Ability::strong:
            return "mixed themes, calculation traces, and delayed analysis";
        case Ability::grandmaster:
            return "reproducible research, preparation, and transfer evidence";
    }
    return {};
}

int ability_rank(const Ability ability) noexcept {
    return static_cast<int>(ability);
}

std::optional<StudyMode> parse_study_mode(const std::string_view text) {
    const auto name = lower_case(text);
    if (name == "learn") {
        return StudyMode::learn;
    }
    if (name == "train") {
        return StudyMode::train;
    }
    if (name == "compete") {
        return StudyMode::compete;
    }
    if (name == "research") {
        return StudyMode::research;
    }
    return std::nullopt;
}

std::string_view study_mode_name(const StudyMode mode) noexcept {
    switch (mode) {
        case StudyMode::learn:
            return "learn";
        case StudyMode::train:
            return "train";
        case StudyMode::compete:
            return "compete";
        case StudyMode::research:
            return "research";
    }
    return "learn";
}

StudyMode default_study_mode(const Ability ability) noexcept {
    switch (ability) {
        case Ability::beginner:
            return StudyMode::learn;
        case Ability::developing:
            return StudyMode::train;
        case Ability::strong:
            return StudyMode::compete;
        case Ability::grandmaster:
            return StudyMode::research;
    }
    return StudyMode::learn;
}

TeachingPolicy TeachingPolicy::for_ability(const Ability ability) noexcept {
    TeachingPolicy policy;
    policy.ability = ability;
    switch (ability) {
        case Ability::beginner:
            policy.default_engine_depth = 10;
            policy.default_multi_pv = 1;
            return policy;
        case Ability::developing:
            policy.default_engine_depth = 14;
            policy.default_multi_pv = 2;
            return policy;
        case Ability::strong:
            policy.default_engine_depth = 18;
            policy.default_multi_pv = 3;
            policy.suggest_next_command = false;
            policy.show_calculation_prompts = true;
            return policy;
        case Ability::grandmaster:
            policy.default_engine_depth = 22;
            policy.default_multi_pv = 5;
            policy.suggest_next_command = false;
            policy.show_calculation_prompts = true;
            return policy;
    }
    return policy;
}

}  // namespace rook
