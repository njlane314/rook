#include "rook/command.hpp"

#include "rook/text.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace rook {

namespace {

using Tokens = std::vector<std::string>;

bool is_ascii_space(const char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' ||
           ch == '\f' || ch == '\v';
}

std::string lower_ascii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](const char ch) {
        if (ch >= 'A' && ch <= 'Z') {
            return static_cast<char>(ch - 'A' + 'a');
        }
        return ch;
    });
    return value;
}

Tokens tokenise(const std::string_view input) {
    constexpr std::size_t maximum_command_size = 64U * 1'024U;
    if (input.size() > maximum_command_size) {
        throw CommandError("command syntax: input exceeds 64 KiB limit");
    }
    if (has_unsafe_utf8(input)) {
        throw CommandError(
            "command syntax: invalid UTF-8 or control byte is not permitted");
    }
    Tokens tokens;
    std::string token;
    bool token_started = false;
    bool quoted = false;
    bool escaped = false;

    for (const char ch : input) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte == 0U) {
            throw CommandError("command syntax: NUL byte is not permitted");
        }
        if (byte == 0x7fU ||
            (byte < 0x20U && (quoted || !is_ascii_space(ch)))) {
            throw CommandError(
                "command syntax: control byte is not permitted");
        }
        if (escaped) {
            token.push_back(ch);
            token_started = true;
            escaped = false;
            continue;
        }
        if (quoted && ch == '\\') {
            escaped = true;
            continue;
        }
        if (ch == '"') {
            quoted = !quoted;
            token_started = true;
            continue;
        }
        if (!quoted && is_ascii_space(ch)) {
            if (token_started) {
                tokens.push_back(std::move(token));
                token.clear();
                token_started = false;
            }
            continue;
        }
        token.push_back(ch);
        token_started = true;
    }

    if (escaped) {
        throw CommandError("command syntax: dangling escape in quoted text");
    }
    if (quoted) {
        throw CommandError("command syntax: unterminated quoted string");
    }
    if (token_started) {
        tokens.push_back(std::move(token));
    }
    return tokens;
}

[[noreturn]] void argument_error(const std::string_view problem,
                                 const std::string_view usage) {
    throw CommandError(std::string(problem) + "; usage: " + std::string(usage));
}

void require_argument_count(const Tokens& tokens,
                            const std::size_t minimum,
                            const std::size_t maximum,
                            const std::string_view usage) {
    const auto count = tokens.size() - 1;
    if (count < minimum) {
        argument_error("missing argument", usage);
    }
    if (count > maximum) {
        argument_error("too many arguments", usage);
    }
}

bool contains_space(const std::string_view value) {
    return std::any_of(value.begin(), value.end(), [](const char ch) {
        return is_ascii_space(ch);
    });
}

bool is_blank(const std::string_view value) {
    return std::all_of(value.begin(), value.end(), [](const char ch) {
        return is_ascii_space(ch);
    });
}

std::string require_atom(const Tokens& tokens,
                         const std::size_t index,
                         const std::string_view usage) {
    const auto& value = tokens[index];
    if (value.empty()) {
        argument_error("argument cannot be empty", usage);
    }
    if (contains_space(value)) {
        argument_error("argument must not contain whitespace", usage);
    }
    return value;
}

std::string require_text(const Tokens& tokens,
                         const std::size_t index,
                         const std::string_view usage) {
    const auto& value = tokens[index];
    if (value.empty() || is_blank(value)) {
        argument_error("text argument cannot be empty", usage);
    }
    return value;
}

template <typename CommandType>
Command no_argument_command(const Tokens& tokens) {
    require_argument_count(tokens, 0, 0, CommandType::name);
    return CommandType{};
}

template <typename CommandType>
Command optional_atom_command(const Tokens& tokens,
                              const std::string_view usage) {
    require_argument_count(tokens, 0, 1, usage);
    if (tokens.size() == 1) {
        return CommandType{};
    }
    return CommandType{require_atom(tokens, 1, usage)};
}

template <typename CommandType>
Command required_atom_command(const Tokens& tokens,
                              const std::string_view usage) {
    require_argument_count(tokens, 1, 1, usage);
    return CommandType{require_atom(tokens, 1, usage)};
}

void require_atom_range(const Tokens& tokens,
                        const std::size_t first,
                        const std::string_view usage) {
    for (std::size_t index = first; index < tokens.size(); ++index) {
        static_cast<void>(require_atom(tokens, index, usage));
    }
}

}  // namespace

Command CommandParser::parse(const std::string_view input) const {
    auto tokens = tokenise(input);
    if (tokens.empty() || tokens.front().empty()) {
        throw CommandError("empty command; use 'help' for the command list");
    }

    const auto verb = lower_ascii(tokens.front());

    if (verb == "help") {
        return no_argument_command<HelpCommand>(tokens);
    }
    if (verb == "quit" || verb == "exit") {
        return no_argument_command<QuitCommand>(tokens);
    }
    if (verb == "clear") {
        return no_argument_command<ClearCommand>(tokens);
    }
    if (verb == "lessons") {
        return no_argument_command<LessonsCommand>(tokens);
    }
    if (verb == "levels") {
        return no_argument_command<LevelsCommand>(tokens);
    }
    if (verb == "level") {
        return required_atom_command<LevelCommand>(tokens, "level <name>");
    }
    if (verb == "learn") {
        return optional_atom_command<LearnCommand>(tokens, "learn [topic]");
    }
    if (verb == "study") {
        return required_atom_command<StudyCommand>(tokens, "study <lesson-id>");
    }
    if (verb == "review") {
        return optional_atom_command<ReviewCommand>(tokens, "review [selector]");
    }
    if (verb == "practise") {
        return optional_atom_command<PractiseCommand>(tokens, "practise [skill]");
    }
    if (verb == "compare") {
        require_argument_count(tokens, 2, 31,
                               "compare <move> <move> [...]");
        require_atom_range(tokens, 1, "compare <move> <move> [...]");
        auto moves = std::vector<std::string>(tokens.begin() + 1, tokens.end());
        return CompareCommand{std::move(moves)};
    }
    if (verb == "rehearse") {
        return required_atom_command<RehearseCommand>(tokens,
                                                       "rehearse <object>");
    }
    if (verb == "prepare") {
        return required_atom_command<PrepareCommand>(tokens, "prepare <object>");
    }
    if (verb == "research") {
        return required_atom_command<ResearchCommand>(tokens,
                                                       "research <object>");
    }
    if (verb == "show") {
        return no_argument_command<ShowCommand>(tokens);
    }
    if (verb == "inspect") {
        return no_argument_command<InspectCommand>(tokens);
    }
    if (verb == "confidence") {
        return required_atom_command<ConfidenceCommand>(
            tokens, "confidence <0..100>");
    }
    if (verb == "candidate") {
        constexpr std::string_view usage = "candidate <move> [quoted-reason]";
        require_argument_count(tokens, 1, 2, usage);
        auto move = require_atom(tokens, 1, usage);
        CandidateCommand command{std::move(move), std::nullopt};
        if (tokens.size() == 3) {
            command.reason = require_text(tokens, 2, usage);
        }
        return command;
    }
    if (verb == "line") {
        constexpr std::string_view usage = "line <move> [...]";
        require_argument_count(tokens, 1,
                               std::numeric_limits<std::size_t>::max(), usage);
        require_atom_range(tokens, 1, usage);
        auto moves = std::vector<std::string>(tokens.begin() + 1, tokens.end());
        return LineCommand{std::move(moves)};
    }
    if (verb == "move") {
        return required_atom_command<MoveCommand>(tokens, "move <uci>");
    }
    if (verb == "plan") {
        constexpr std::string_view usage = "plan <concept-or-quoted-prose>";
        require_argument_count(tokens, 1, 1, usage);
        auto text = require_text(tokens, 1, usage);
        return PlanCommand{std::move(text)};
    }
    if (verb == "hint") {
        return no_argument_command<HintCommand>(tokens);
    }
    if (verb == "why") {
        return no_argument_command<WhyCommand>(tokens);
    }
    if (verb == "reveal") {
        return no_argument_command<RevealCommand>(tokens);
    }
    if (verb == "source") {
        return no_argument_command<SourceCommand>(tokens);
    }
    if (verb == "remember") {
        return no_argument_command<RememberCommand>(tokens);
    }
    if (verb == "next") {
        return no_argument_command<NextCommand>(tokens);
    }
    if (verb == "prev" || verb == "back") {
        return no_argument_command<PreviousCommand>(tokens);
    }
    if (verb == "skip") {
        return no_argument_command<SkipCommand>(tokens);
    }
    if (verb == "status") {
        return no_argument_command<StatusCommand>(tokens);
    }
    if (verb == "engine") {
        return no_argument_command<EngineCommand>(tokens);
    }

    throw CommandError("unknown command '" + tokens.front() +
                       "'; use 'help' for the command list");
}

Command parse_command(const std::string_view input) {
    return CommandParser{}.parse(input);
}

std::string_view command_name(const Command& command) noexcept {
    return std::visit([](const auto& value) { return value.name; }, command);
}

}  // namespace rook
