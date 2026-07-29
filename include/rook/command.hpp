#pragma once

#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace rook {

struct HelpCommand final {
    static constexpr std::string_view name = "help";
    bool operator==(const HelpCommand&) const = default;
};

struct QuitCommand final {
    static constexpr std::string_view name = "quit";
    bool operator==(const QuitCommand&) const = default;
};

struct ClearCommand final {
    static constexpr std::string_view name = "clear";
    bool operator==(const ClearCommand&) const = default;
};

struct LessonsCommand final {
    static constexpr std::string_view name = "lessons";
    bool operator==(const LessonsCommand&) const = default;
};

struct LevelsCommand final {
    static constexpr std::string_view name = "levels";
    bool operator==(const LevelsCommand&) const = default;
};

struct LevelCommand final {
    static constexpr std::string_view name = "level";
    std::string level;

    bool operator==(const LevelCommand&) const = default;
};

struct LearnCommand final {
    static constexpr std::string_view name = "learn";
    std::optional<std::string> topic;

    bool operator==(const LearnCommand&) const = default;
};

struct StudyCommand final {
    static constexpr std::string_view name = "study";
    std::string lesson;

    bool operator==(const StudyCommand&) const = default;
};

struct ReviewCommand final {
    static constexpr std::string_view name = "review";
    std::optional<std::string> selector;

    bool operator==(const ReviewCommand&) const = default;
};

struct PractiseCommand final {
    static constexpr std::string_view name = "practise";
    std::optional<std::string> skill;

    bool operator==(const PractiseCommand&) const = default;
};

struct CompareCommand final {
    static constexpr std::string_view name = "compare";
    std::vector<std::string> moves;

    bool operator==(const CompareCommand&) const = default;
};

struct RehearseCommand final {
    static constexpr std::string_view name = "rehearse";
    std::string object;

    bool operator==(const RehearseCommand&) const = default;
};

struct PrepareCommand final {
    static constexpr std::string_view name = "prepare";
    std::string object;

    bool operator==(const PrepareCommand&) const = default;
};

struct ResearchCommand final {
    static constexpr std::string_view name = "research";
    std::string object;

    bool operator==(const ResearchCommand&) const = default;
};

struct ShowCommand final {
    static constexpr std::string_view name = "show";
    bool operator==(const ShowCommand&) const = default;
};

struct InspectCommand final {
    static constexpr std::string_view name = "inspect";
    bool operator==(const InspectCommand&) const = default;
};

struct ConfidenceCommand final {
    static constexpr std::string_view name = "confidence";
    std::string percentage;

    bool operator==(const ConfidenceCommand&) const = default;
};

struct CandidateCommand final {
    static constexpr std::string_view name = "candidate";
    std::string move;
    std::optional<std::string> reason;

    bool operator==(const CandidateCommand&) const = default;
};

struct LineCommand final {
    static constexpr std::string_view name = "line";
    std::vector<std::string> moves;

    bool operator==(const LineCommand&) const = default;
};

struct MoveCommand final {
    static constexpr std::string_view name = "move";
    std::string uci;

    bool operator==(const MoveCommand&) const = default;
};

struct PlanCommand final {
    static constexpr std::string_view name = "plan";
    std::string text;

    bool operator==(const PlanCommand&) const = default;
};

struct HintCommand final {
    static constexpr std::string_view name = "hint";
    bool operator==(const HintCommand&) const = default;
};

struct WhyCommand final {
    static constexpr std::string_view name = "why";
    bool operator==(const WhyCommand&) const = default;
};

struct RevealCommand final {
    static constexpr std::string_view name = "reveal";
    bool operator==(const RevealCommand&) const = default;
};

struct SourceCommand final {
    static constexpr std::string_view name = "source";
    bool operator==(const SourceCommand&) const = default;
};

struct RememberCommand final {
    static constexpr std::string_view name = "remember";
    bool operator==(const RememberCommand&) const = default;
};

struct NextCommand final {
    static constexpr std::string_view name = "next";
    bool operator==(const NextCommand&) const = default;
};

struct PreviousCommand final {
    static constexpr std::string_view name = "prev";
    bool operator==(const PreviousCommand&) const = default;
};

struct SkipCommand final {
    static constexpr std::string_view name = "skip";
    bool operator==(const SkipCommand&) const = default;
};

struct StatusCommand final {
    static constexpr std::string_view name = "status";
    bool operator==(const StatusCommand&) const = default;
};

struct EngineCommand final {
    static constexpr std::string_view name = "engine";
    bool operator==(const EngineCommand&) const = default;
};

using Command = std::variant<
    HelpCommand,
    QuitCommand,
    ClearCommand,
    LessonsCommand,
    LevelsCommand,
    LevelCommand,
    LearnCommand,
    StudyCommand,
    ReviewCommand,
    PractiseCommand,
    CompareCommand,
    RehearseCommand,
    PrepareCommand,
    ResearchCommand,
    ShowCommand,
    InspectCommand,
    ConfidenceCommand,
    CandidateCommand,
    LineCommand,
    MoveCommand,
    PlanCommand,
    HintCommand,
    WhyCommand,
    RevealCommand,
    SourceCommand,
    RememberCommand,
    NextCommand,
    PreviousCommand,
    SkipCommand,
    StatusCommand,
    EngineCommand>;

class CommandError final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class CommandParser final {
public:
    [[nodiscard]] Command parse(std::string_view input) const;
};

[[nodiscard]] Command parse_command(std::string_view input);
[[nodiscard]] std::string_view command_name(const Command& command) noexcept;

template <typename CommandType>
[[nodiscard]] bool is_command(const Command& command) noexcept {
    return std::holds_alternative<CommandType>(command);
}

template <typename CommandType>
[[nodiscard]] const CommandType* command_if(const Command& command) noexcept {
    return std::get_if<CommandType>(&command);
}

template <typename CommandType>
[[nodiscard]] CommandType* command_if(Command& command) noexcept {
    return std::get_if<CommandType>(&command);
}

}  // namespace rook
