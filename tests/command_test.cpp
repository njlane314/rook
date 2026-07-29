#include "rook/command.hpp"

#include <exception>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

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

    void expect_error(const std::string_view input,
                      const std::string_view fragment,
                      const std::string_view description) {
        try {
            static_cast<void>(rook::parse_command(input));
            check(false, description);
        } catch (const rook::CommandError& error) {
            check(std::string_view(error.what()).find(fragment) !=
                      std::string_view::npos,
                  description);
        } catch (const std::exception&) {
            check(false, description);
        }
    }

    [[nodiscard]] int finish() const {
        if (failures_ != 0) {
            std::cerr << failures_ << " of " << checks_ << " checks failed\n";
            return 1;
        }
        std::cout << "command tests passed (" << checks_ << " checks)\n";
        return 0;
    }

private:
    int checks_ = 0;
    int failures_ = 0;
};

template <typename CommandType>
CommandType parse_as(TestSuite& suite,
                     const std::string_view input,
                     const std::string_view description) {
    auto command = rook::parse_command(input);
    const auto* value = rook::command_if<CommandType>(command);
    suite.check(value != nullptr, description);
    suite.check(rook::is_command<CommandType>(command),
                "is_command agrees with command_if");
    suite.check(rook::command_name(command) == CommandType::name,
                "command_name returns the canonical verb");
    if (value == nullptr) {
        throw std::runtime_error("valid-command test selected the wrong type");
    }
    return *value;
}

void test_simple_commands(TestSuite& suite) {
    static_cast<void>(
        parse_as<rook::HelpCommand>(suite, "help", "parse help"));
    static_cast<void>(
        parse_as<rook::QuitCommand>(suite, "quit", "parse quit"));
    static_cast<void>(
        parse_as<rook::ClearCommand>(suite, "clear", "parse clear"));
    static_cast<void>(
        parse_as<rook::LessonsCommand>(suite, "lessons", "parse lessons"));
    static_cast<void>(
        parse_as<rook::LevelsCommand>(suite, "levels", "parse levels"));
    static_cast<void>(
        parse_as<rook::ShowCommand>(suite, "show", "parse show"));
    static_cast<void>(
        parse_as<rook::InspectCommand>(suite, "inspect", "parse inspect"));
    static_cast<void>(
        parse_as<rook::HintCommand>(suite, "hint", "parse hint"));
    static_cast<void>(
        parse_as<rook::WhyCommand>(suite, "why", "parse why"));
    static_cast<void>(
        parse_as<rook::RevealCommand>(suite, "reveal", "parse reveal"));
    static_cast<void>(
        parse_as<rook::SourceCommand>(suite, "source", "parse source"));
    static_cast<void>(
        parse_as<rook::RememberCommand>(suite, "remember", "parse remember"));
    static_cast<void>(
        parse_as<rook::NextCommand>(suite, "next", "parse next"));
    static_cast<void>(
        parse_as<rook::PreviousCommand>(suite, "prev", "parse prev"));
    static_cast<void>(
        parse_as<rook::SkipCommand>(suite, "skip", "parse skip"));
    static_cast<void>(
        parse_as<rook::StatusCommand>(suite, "status", "parse status"));
    static_cast<void>(
        parse_as<rook::EngineCommand>(suite, "engine", "parse engine"));
}

void test_aliases_and_whitespace(TestSuite& suite) {
    auto quit = parse_as<rook::QuitCommand>(
        suite, "\tEXIT  \n", "exit is a case-insensitive quit alias");
    suite.check(quit == rook::QuitCommand{}, "quit alias has no hidden state");

    auto previous = parse_as<rook::PreviousCommand>(
        suite, " back ", "back is the previous-command alias");
    suite.check(previous == rook::PreviousCommand{},
                "previous alias has no hidden state");
}

void test_scalar_arguments(TestSuite& suite) {
    const auto level = parse_as<rook::LevelCommand>(
        suite, "level master", "parse level name");
    suite.check(level.level == "master", "level retains its name");

    const auto learn_all =
        parse_as<rook::LearnCommand>(suite, "learn", "parse bare learn");
    suite.check(!learn_all.topic.has_value(), "bare learn has no topic");
    const auto learn_topic = parse_as<rook::LearnCommand>(
        suite, "learn forks", "parse learn topic");
    suite.check(learn_topic.topic == "forks", "learn retains its topic");

    const auto study = parse_as<rook::StudyCommand>(
        suite, "study opening-centre", "parse study lesson");
    suite.check(study.lesson == "opening-centre",
                "study retains its lesson identifier");

    const auto review_all =
        parse_as<rook::ReviewCommand>(suite, "review", "parse bare review");
    suite.check(!review_all.selector.has_value(),
                "bare review has no selector");
    const auto review = parse_as<rook::ReviewCommand>(
        suite, "review game:last", "parse review selector");
    suite.check(review.selector == "game:last",
                "review retains its selector");

    const auto practise_all = parse_as<rook::PractiseCommand>(
        suite, "practise", "parse bare practise");
    suite.check(!practise_all.skill.has_value(),
                "bare practise has no skill");
    const auto practise = parse_as<rook::PractiseCommand>(
        suite, "practise strategy.piece-routing", "parse practise skill");
    suite.check(practise.skill == "strategy.piece-routing",
                "practise retains its skill");

    const auto rehearse = parse_as<rook::RehearseCommand>(
        suite, "rehearse repertoire:black", "parse rehearse object");
    suite.check(rehearse.object == "repertoire:black",
                "rehearse retains its object");
    const auto prepare = parse_as<rook::PrepareCommand>(
        suite, "prepare opponent:carlsen", "parse prepare object");
    suite.check(prepare.object == "opponent:carlsen",
                "prepare retains its object");
    const auto research = parse_as<rook::ResearchCommand>(
        suite, "research position:current", "parse research object");
    suite.check(research.object == "position:current",
                "research retains its object");

    const auto confidence = parse_as<rook::ConfidenceCommand>(
        suite, "confidence 85", "parse pre-commit confidence");
    suite.check(confidence.percentage == "85",
                "confidence retains its percentage");

    const auto move =
        parse_as<rook::MoveCommand>(suite, "move e2e4", "parse UCI move");
    suite.check(move.uci == "e2e4", "move retains UCI notation");
}

void test_move_lists(TestSuite& suite) {
    const auto compare = parse_as<rook::CompareCommand>(
        suite, "compare e2e4 d2d4 g1f3", "parse candidate comparison");
    suite.check(compare.moves ==
                    std::vector<std::string>{"e2e4", "d2d4", "g1f3"},
                "compare preserves move order");

    const auto line = parse_as<rook::LineCommand>(
        suite, "line e2e4 e7e5 g1f3", "parse calculated line");
    suite.check(line.moves ==
                    std::vector<std::string>{"e2e4", "e7e5", "g1f3"},
                "line preserves move order");
}

void test_quoted_prose(TestSuite& suite) {
    const auto candidate = parse_as<rook::CandidateCommand>(
        suite, "candidate g1f3", "parse candidate without reason");
    suite.check(candidate.move == "g1f3", "candidate retains its move");
    suite.check(!candidate.reason.has_value(),
                "candidate reason is genuinely optional");

    const auto reasoned = parse_as<rook::CandidateCommand>(
        suite,
        R"(candidate g1f3 "develops with tempo")",
        "parse quoted candidate reason");
    suite.check(reasoned.reason == "develops with tempo",
                "candidate retains quoted prose");

    const auto escaped = parse_as<rook::CandidateCommand>(
        suite,
        R"(candidate g1f3 "the \"forcing\" move")",
        "parse escaped quote in prose");
    suite.check(escaped.reason == "the \"forcing\" move",
                "quoted prose unescapes an escaped quote");

    const auto backslash = parse_as<rook::CandidateCommand>(
        suite,
        R"(candidate g1f3 "route \\ through f1")",
        "parse escaped backslash in prose");
    suite.check(backslash.reason == "route \\ through f1",
                "quoted prose unescapes an escaped backslash");

    const auto structured_plan = parse_as<rook::PlanCommand>(
        suite, "plan king-safety", "parse structured plan concept");
    suite.check(structured_plan.text == "king-safety",
                "plan retains a structured concept");

    const auto prose = parse_as<rook::PlanCommand>(
        suite,
        R"(plan "improve the least active piece")",
        "parse quoted strategic plan");
    suite.check(prose.text == "improve the least active piece",
                "plan retains quoted prose");
}

void test_mutable_access(TestSuite& suite) {
    rook::Command command = rook::MoveCommand{"e2e4"};
    auto* move = rook::command_if<rook::MoveCommand>(command);
    suite.check(move != nullptr, "mutable command_if finds the value");
    if (move != nullptr) {
        move->uci = "d2d4";
    }
    const rook::Command& constant = command;
    const auto* changed = rook::command_if<rook::MoveCommand>(constant);
    suite.check(changed != nullptr && changed->uci == "d2d4",
                "mutable command_if changes the held value");
    suite.check(rook::command_if<rook::PlanCommand>(constant) == nullptr,
                "command_if rejects a different command type");
}

void test_errors(TestSuite& suite) {
    suite.expect_error("", "empty command", "reject empty input");
    suite.expect_error(" \t\n", "empty command", "reject blank input");
    suite.expect_error("\"\"", "empty command", "reject an empty quoted verb");
    suite.expect_error("frobnicate", "unknown command",
                       "reject an unknown command");
    suite.expect_error(R"(plan "unfinished)", "unterminated quoted string",
                       "reject unterminated quoted prose");
    suite.expect_error("plan \"unfinished\\", "dangling escape",
                       "reject dangling quoted escape");

    const std::string nul_input{"help\0", 5};
    suite.expect_error(nul_input, "NUL byte", "reject embedded NUL");
    suite.expect_error("candidate e2e4 \"safe\x1b[2Jforged\"",
                       "control byte", "reject terminal control bytes");
    suite.expect_error("plan \"line\tbreak\"", "control byte",
                       "reject controls inside quoted prose");
    std::string raw_c1 = "plan safe";
    raw_c1.push_back(static_cast<char>(0x9b));
    suite.expect_error(raw_c1, "control byte",
                       "reject a raw C1 terminal control");
    suite.expect_error("plan \"safe\xc2\x9b\"", "control byte",
                       "reject a UTF-8 encoded C1 terminal control");

    const std::vector<std::string_view> no_argument_commands = {
        "help",   "quit",   "exit",   "clear", "lessons", "levels",
        "show",   "inspect", "hint",   "why",   "reveal",  "source",
        "remember", "next", "prev",   "back",  "skip",    "status",
        "engine"};
    for (const auto verb : no_argument_commands) {
        const auto input = std::string(verb) + " extra";
        suite.expect_error(input, "too many arguments",
                           "reject a trailing argument on " + std::string(verb));
    }

    suite.expect_error("level", "usage: level <name>",
                       "level requires a name");
    suite.expect_error("study", "usage: study <lesson-id>",
                       "study requires an identifier");
    suite.expect_error("compare", "usage: compare",
                       "compare requires moves");
    suite.expect_error("compare e2e4", "usage: compare",
                       "compare requires two moves");
    suite.expect_error("rehearse", "usage: rehearse <object>",
                       "rehearse requires an object");
    suite.expect_error("prepare", "usage: prepare <object>",
                       "prepare requires an object");
    suite.expect_error("research", "usage: research <object>",
                       "research requires an object");
    suite.expect_error("candidate", "usage: candidate <move>",
                       "candidate requires a move");
    suite.expect_error("confidence", "usage: confidence <0..100>",
                       "confidence requires a percentage");
    suite.expect_error("line", "usage: line <move>",
                       "line requires a move");
    suite.expect_error("move", "usage: move <uci>",
                       "move requires UCI notation");
    suite.expect_error("plan", "usage: plan",
                       "plan requires a response");

    suite.expect_error("learn forks pins", "too many arguments",
                       "learn rejects trailing arguments");
    suite.expect_error("review game:last extra", "too many arguments",
                       "review rejects trailing arguments");
    suite.expect_error("practise forks extra", "too many arguments",
                       "practise rejects trailing arguments");
    suite.expect_error("candidate e2e4 develops with tempo",
                       "too many arguments",
                       "candidate requires a quoted multiword reason");
    suite.expect_error("confidence 80 extra", "too many arguments",
                       "confidence rejects trailing arguments");
    suite.expect_error("plan improve the worst piece", "too many arguments",
                       "plan requires quotes around multiword prose");

    suite.expect_error(R"(level "master track")", "must not contain whitespace",
                       "level rejects prose");
    suite.expect_error(R"(study "opening centre")",
                       "must not contain whitespace",
                       "study rejects prose");
    suite.expect_error(R"(learn "opening themes")",
                       "must not contain whitespace",
                       "learn topic rejects prose");
    suite.expect_error(R"(review "last game")", "must not contain whitespace",
                       "review selector rejects prose");
    suite.expect_error(R"(practise "piece routing")",
                       "must not contain whitespace",
                       "practise skill rejects prose");
    suite.expect_error(R"(compare e2e4 "d2d4 because")",
                       "must not contain whitespace",
                       "compare rejects prose");
    suite.expect_error(R"(line "e2e4 e7e5")", "must not contain whitespace",
                       "line rejects prose");

    suite.expect_error("level \"\"", "cannot be empty",
                       "level rejects an empty argument");
    suite.expect_error("candidate e2e4 \"\"", "text argument cannot be empty",
                       "candidate rejects an empty reason");
    suite.expect_error("plan \"   \"", "text argument cannot be empty",
                       "plan rejects blank prose");
    suite.expect_error(std::string(64U * 1'024U + 1U, 'x'), "64 KiB",
                       "oversized command input is rejected before tokenising");

    std::string too_many = "compare";
    for (int count = 0; count < 32; ++count) {
        too_many += " e2e4";
    }
    suite.expect_error(too_many, "too many arguments",
                       "candidate comparison is bounded to UCI root capacity");
}

}  // namespace

int main() {
    TestSuite suite;
    try {
        test_simple_commands(suite);
        test_aliases_and_whitespace(suite);
        test_scalar_arguments(suite);
        test_move_lists(suite);
        test_quoted_prose(suite);
        test_mutable_access(suite);
        test_errors(suite);
    } catch (const std::exception& error) {
        std::cerr << "fatal test error: " << error.what() << '\n';
        return 1;
    }
    return suite.finish();
}
