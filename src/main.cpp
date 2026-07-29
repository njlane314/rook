#include "rook/analyser.hpp"
#include "rook/learner.hpp"
#include "rook/lesson.hpp"
#include "rook/native_engine.hpp"
#include "rook/renderer.hpp"
#include "rook/session.hpp"
#include "rook/svg_board.hpp"
#include "rook/text.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include <unistd.h>

namespace {

constexpr std::string_view version = "1.0.0";

bool has_control_byte(const std::string_view value) noexcept {
    return rook::has_unsafe_utf8(value) ||
           std::any_of(value.begin(), value.end(), [](const char ch) {
        const auto byte = static_cast<unsigned char>(ch);
        return byte < 0x20U || byte == 0x7fU;
    });
}

void usage(std::ostream& output) {
    output
        << "usage: rook [options] [command]\n\n"
        << "A command-driven chess teaching instrument. With no command, rook\n"
        << "starts an interactive session; commands remain usable through pipes.\n\n"
        << "options:\n"
        << "  --database FILE     mined grandmaster exercise database\n"
        << "  --board FILE        opt-in live standalone SVG\n"
        << "  --state FILE        learner projection; 'none' is ephemeral\n"
        << "  --engine ENGINE     'native' (default), 'none', or UCI path\n"
        << "  --engine-timeout S  analysis timeout in seconds (default: 30)\n"
        << "  --plain             disable ANSI colour\n"
        << "  --one-shot          run the command and exit\n"
        << "  --version           print the version\n"
        << "  --help              show this help\n\n"
        << "examples:\n"
        << "  rook\n"
        << "  rook --one-shot lessons\n"
        << "  rook --board .rook-board.svg learn\n"
        << "  printf 'learn\\ninspect\\nhint\\nreveal\\nquit\\n' | rook --plain\n";
}

std::filesystem::path default_database_path(const char* program) {
    std::filesystem::path program_path = program;
    if (program_path.parent_path().empty()) {
        bool found_program = false;
        if (const char* configured_path = std::getenv("PATH");
            configured_path != nullptr && !has_control_byte(configured_path)) {
            const std::string_view search_path{configured_path};
            std::size_t begin = 0;
            while (begin <= search_path.size()) {
                const std::size_t end = search_path.find(':', begin);
                const auto component = search_path.substr(
                    begin, end == std::string_view::npos
                               ? search_path.size() - begin
                               : end - begin);
                const auto directory = component.empty()
                                           ? std::filesystem::path{"."}
                                           : std::filesystem::path{component};
                const auto candidate = directory / program_path;
                std::error_code candidate_error;
                if (std::filesystem::is_regular_file(candidate,
                                                     candidate_error) &&
                    ::access(candidate.c_str(), X_OK) == 0) {
                    program_path = candidate;
                    found_program = true;
                    break;
                }
                if (end == std::string_view::npos) {
                    break;
                }
                begin = end + 1;
            }
        }
        if (!found_program) {
            return {};
        }
    }

    std::error_code error;
    const auto executable =
        std::filesystem::weakly_canonical(program_path, error);
    if (!error) {
        const auto beside_build =
            executable.parent_path() / "grandmasters.rookdb";
        if (std::filesystem::is_regular_file(beside_build)) {
            return beside_build;
        }
        const auto installed = executable.parent_path().parent_path() / "share" /
                               "rook" / "data" / "grandmasters.rookdb";
        if (std::filesystem::is_regular_file(installed)) {
            return installed;
        }
    }
    return {};
}

std::string quote_command_part(const std::string_view part) {
    if (!part.empty() &&
        part.find_first_of(" \t\n\r\f\v\"") == std::string_view::npos) {
        return std::string(part);
    }
    std::string result = "\"";
    for (const char ch : part) {
        if (ch == '\\' || ch == '"') {
            result.push_back('\\');
        }
        result.push_back(ch);
    }
    result.push_back('"');
    return result;
}

std::string command_text(const std::vector<std::string>& parts) {
    std::string result;
    for (const auto& part : parts) {
        if (!result.empty()) {
            result.push_back(' ');
        }
        result += quote_command_part(part);
    }
    return result;
}

int parse_timeout(const std::string_view value) {
    int seconds = 0;
    const auto parsed =
        std::from_chars(value.data(), value.data() + value.size(), seconds);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
        seconds < 1 || seconds > 3600) {
        throw std::runtime_error(
            "--engine-timeout expects an integer from 1 to 3600");
    }
    return seconds;
}

void print_reply(const rook::Reply& reply,
                 const rook::TutorSession& session,
                 const rook::TerminalRenderer& renderer,
                 const rook::SvgBoardRenderer& board_renderer,
                 const std::filesystem::path& board_path) {
    if (reply.clear) {
        renderer.clear(std::cout);
    }
    for (const auto& line : reply.lines) {
        std::cout << line << '\n';
    }
    for (const auto& diagnostic : reply.diagnostics) {
        std::cerr << diagnostic << '\n';
    }
    if (reply.redraw) {
        const auto view = session.view();
        if (!board_path.empty() && view.has_lesson) {
            board_renderer.write(view, board_path);
        }
        renderer.draw(view, std::cout);
        if (!board_path.empty() && view.has_lesson) {
            std::cout << "BOARD      " << board_path.string()
                      << "  (standalone SVG; refreshes itself)\n\n";
        }
    }
}

}  // namespace

int main(const int argc, char** argv) {
    try {
        auto database_path = default_database_path(argv[0]);
        std::filesystem::path board_path;
        std::filesystem::path state_path = ".rook-progress.tsv";
        std::string engine_path;
        int engine_timeout = 30;
        bool force_plain = false;
        bool one_shot = false;
        bool end_options = false;
        std::vector<std::string> command_parts;

        if (const char* configured = std::getenv("ROOK_DATABASE");
            configured != nullptr && *configured != '\0') {
            if (has_control_byte(configured)) {
                std::cerr << "rook: ROOK_DATABASE contains a control byte\n";
                return 64;
            }
            database_path = configured;
        }
        if (const char* configured = std::getenv("ROOK_BOARD");
            configured != nullptr && *configured != '\0') {
            if (has_control_byte(configured)) {
                std::cerr << "rook: ROOK_BOARD contains a control byte\n";
                return 64;
            }
            board_path = std::string_view(configured) == "none"
                             ? std::filesystem::path{}
                             : std::filesystem::path{configured};
        }
        if (const char* configured = std::getenv("ROOK_STATE");
            configured != nullptr && *configured != '\0') {
            if (has_control_byte(configured)) {
                std::cerr << "rook: ROOK_STATE contains a control byte\n";
                return 64;
            }
            state_path = std::string_view(configured) == "none"
                             ? std::filesystem::path{}
                             : std::filesystem::path{configured};
        }
        if (const char* configured = std::getenv("ROOK_ENGINE");
            configured != nullptr && *configured != '\0') {
            if (has_control_byte(configured)) {
                std::cerr << "rook: ROOK_ENGINE contains a control byte\n";
                return 64;
            }
            engine_path = configured;
        }

        for (int index = 1; index < argc; ++index) {
            const std::string argument = argv[index];
            if (!end_options && argument == "--") {
                end_options = true;
                continue;
            }
            if (!end_options && argument == "--help") {
                usage(std::cout);
                return 0;
            }
            if (!end_options && argument == "--version") {
                std::cout << "rook " << version << '\n';
                return 0;
            }
            if (!end_options && argument == "--plain") {
                force_plain = true;
                continue;
            }
            if (!end_options && argument == "--one-shot") {
                one_shot = true;
                continue;
            }
            if (!end_options &&
                (argument == "--database" || argument == "--board" ||
                 argument == "--state" || argument == "--engine" ||
                 argument == "--engine-timeout")) {
                if (index + 1 >= argc) {
                    std::cerr << "rook: " << argument << " requires a value\n";
                    return 64;
                }
                const std::string value = argv[++index];
                if (value.empty() || has_control_byte(value)) {
                    std::cerr << "rook: " << argument
                              << " requires a non-empty value without control bytes\n";
                    return 64;
                }
                if (argument == "--database") {
                    database_path = value;
                } else if (argument == "--board") {
                    board_path = value == "none" ? std::filesystem::path{}
                                                   : std::filesystem::path{value};
                } else if (argument == "--state") {
                    state_path = value == "none" ? std::filesystem::path{}
                                                   : std::filesystem::path{value};
                } else if (argument == "--engine") {
                    engine_path = value;
                } else {
                    try {
                        engine_timeout = parse_timeout(value);
                    } catch (const std::exception& error) {
                        std::cerr << "rook: " << error.what() << '\n';
                        return 64;
                    }
                }
                continue;
            }
            if (!end_options && !argument.empty() && argument.front() == '-') {
                std::cerr << "rook: unknown option\n";
                return 64;
            }
            command_parts.push_back(argument);
        }

        if (database_path.empty()) {
            throw std::runtime_error(
                "cannot locate grandmasters.rookdb beside the executable; "
                "use --database FILE or ROOK_DATABASE");
        }

        rook::LessonStore lesson_store;
        lesson_store.load_database(database_path);
        rook::LearnerModel learner{state_path};

        std::unique_ptr<rook::Analyser> analyser;
        if (engine_path.empty() || engine_path == "native") {
            analyser = std::make_unique<rook::NativeEngine>();
        } else if (engine_path == "none") {
            analyser = std::make_unique<rook::NullAnalyser>();
        } else {
            analyser = std::make_unique<rook::UciAnalyser>(
                engine_path, std::chrono::seconds(engine_timeout));
        }
        rook::AnalysisWorker analysis{std::move(analyser)};
        rook::TutorSession session{lesson_store, learner, analysis};

        const bool output_is_terminal = ::isatty(STDOUT_FILENO) != 0;
        const bool input_is_terminal = ::isatty(STDIN_FILENO) != 0;
        const bool no_colour = std::getenv("NO_COLOR") != nullptr;
        const bool dumb_terminal = [] {
            const char* term = std::getenv("TERM");
            return term != nullptr && std::string_view(term) == "dumb";
        }();
        rook::TerminalRenderer renderer{output_is_terminal && !force_plain &&
                                        !no_colour && !dumb_terminal};
        rook::SvgBoardRenderer board_renderer;

        int final_status = 0;
        if (command_parts.empty()) {
            renderer.banner(std::cout);
            if (session.view().has_lesson) {
                std::cout << "RECOVERED  previous tutor session\n";
                const auto view = session.view();
                if (!board_path.empty()) {
                    board_renderer.write(view, board_path);
                }
                renderer.draw(view, std::cout);
                if (!board_path.empty()) {
                    std::cout << "BOARD      " << board_path.string()
                              << "  (standalone SVG; refreshes itself)\n\n";
                }
            }
        } else {
            const auto reply = session.dispatch(command_text(command_parts));
            print_reply(reply, session, renderer, board_renderer, board_path);
            final_status = reply.exit_code;
            if (one_shot && session.view().analysis_requested) {
                while (session.view().analysis_pending) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                }
                const auto analysis_reply = session.dispatch("engine");
                print_reply(analysis_reply, session, renderer, board_renderer,
                            board_path);
                if (analysis_reply.exit_code != 0) {
                    final_status = analysis_reply.exit_code;
                }
            }
            if (reply.quit || one_shot) {
                return final_status;
            }
        }

        std::string input;
        while (true) {
            if (input_is_terminal) {
                std::cout << session.prompt() << std::flush;
            }
            if (!std::getline(std::cin, input)) {
                if (input_is_terminal) {
                    std::cout << '\n';
                }
                break;
            }
            const auto reply = session.dispatch(input);
            print_reply(reply, session, renderer, board_renderer, board_path);
            if (!input_is_terminal && reply.exit_code != 0) {
                final_status = reply.exit_code;
            }
            if (reply.quit) {
                break;
            }
        }
        return input_is_terminal ? 0 : final_status;
    } catch (const std::exception& error) {
        std::cerr << "rook: " << error.what() << '\n';
        return 1;
    }
}
