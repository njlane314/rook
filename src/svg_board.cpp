#include "rook/svg_board.hpp"

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <fcntl.h>
#include <locale>
#include <optional>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

#include <sys/stat.h>
#include <unistd.h>

namespace rook {

namespace {

constexpr int canvas_width = 720;
constexpr int canvas_height = 856;
constexpr int board_left = 40;
constexpr int board_top = 96;
constexpr int square_size = 80;
constexpr int board_size = square_size * 8;

struct MoveSquares {
    std::string from;
    std::string to;
};

[[nodiscard]] bool xml_scalar(const std::uint32_t value) noexcept {
    return value == 0x09U || value == 0x0aU || value == 0x0dU ||
           (value >= 0x20U && value <= 0xd7ffU) ||
           (value >= 0xe000U && value <= 0xfffdU) ||
           (value >= 0x10000U && value <= 0x10ffffU);
}

[[nodiscard]] std::string xml_escape(const std::string_view text) {
    std::string escaped;
    escaped.reserve(text.size());

    for (std::size_t index = 0; index < text.size();) {
        const auto first = static_cast<unsigned char>(text[index]);
        if (first < 0x80U) {
            switch (first) {
            case '&':
                escaped += "&amp;";
                break;
            case '<':
                escaped += "&lt;";
                break;
            case '>':
                escaped += "&gt;";
                break;
            case '\"':
                escaped += "&quot;";
                break;
            case '\'':
                escaped += "&apos;";
                break;
            case '\t':
                escaped += "&#9;";
                break;
            case '\n':
                escaped += "&#10;";
                break;
            case '\r':
                escaped += "&#13;";
                break;
            default:
                if (xml_scalar(first)) {
                    escaped.push_back(static_cast<char>(first));
                } else {
                    escaped += "&#xfffd;";
                }
                break;
            }
            ++index;
            continue;
        }

        std::size_t length = 0;
        std::uint32_t value = 0;
        std::uint32_t minimum = 0;
        if (first >= 0xc2U && first <= 0xdfU) {
            length = 2;
            value = first & 0x1fU;
            minimum = 0x80U;
        } else if (first >= 0xe0U && first <= 0xefU) {
            length = 3;
            value = first & 0x0fU;
            minimum = 0x800U;
        } else if (first >= 0xf0U && first <= 0xf4U) {
            length = 4;
            value = first & 0x07U;
            minimum = 0x10000U;
        }

        bool valid = length != 0 && index + length <= text.size();
        if (valid) {
            for (std::size_t offset = 1; offset < length; ++offset) {
                const auto byte =
                    static_cast<unsigned char>(text[index + offset]);
                if ((byte & 0xc0U) != 0x80U) {
                    valid = false;
                    break;
                }
                value = (value << 6U) | (byte & 0x3fU);
            }
            valid = valid && value >= minimum && xml_scalar(value);
        }

        if (!valid) {
            escaped += "&#xfffd;";
            ++index;
            continue;
        }
        escaped.append(text.substr(index, length));
        index += length;
    }
    return escaped;
}

[[nodiscard]] bool valid_square(const char file, const char rank) noexcept {
    return file >= 'a' && file <= 'h' && rank >= '1' && rank <= '8';
}

[[nodiscard]] std::optional<MoveSquares>
move_squares(const std::optional<std::string>& move) {
    if (!move.has_value() || (move->size() != 4 && move->size() != 5) ||
        !valid_square((*move)[0], (*move)[1]) ||
        !valid_square((*move)[2], (*move)[3])) {
        return std::nullopt;
    }
    if (move->size() == 5 && (*move)[4] != 'q' && (*move)[4] != 'r' &&
        (*move)[4] != 'b' && (*move)[4] != 'n') {
        return std::nullopt;
    }
    return MoveSquares{move->substr(0, 2), move->substr(2, 2)};
}

[[nodiscard]] std::string square_name(const int file, const int rank) {
    std::string square;
    square.push_back(static_cast<char>('a' + file));
    square.push_back(static_cast<char>('0' + rank));
    return square;
}

[[nodiscard]] std::string side_name(const ViewModel& view) {
    return view.position.side_to_move() == Colour::white ? "White" : "Black";
}

[[nodiscard]] std::string display_title(const ViewModel& view) {
    if (view.blind_review) {
        return "ROOK // blind retrieval";
    }
    if (!view.title.empty()) {
        return "ROOK // " + view.title;
    }
    return "ROOK // chessboard";
}

[[nodiscard]] std::string display_status(const ViewModel& view) {
    std::ostringstream status;
    status.imbue(std::locale::classic());
    if (!view.has_lesson) {
        status << "NO LESSON";
    } else if (view.checkpoint_count == 0) {
        status << "CHECKPOINT --";
    } else {
        const auto ordinal =
            view.checkpoint_index == static_cast<std::size_t>(-1)
                ? view.checkpoint_index
                : view.checkpoint_index + 1;
        status << "CHECKPOINT " << ordinal << '/' << view.checkpoint_count;
    }
    status << " // "
           << (view.blind_review
                   ? "retrieval"
                   : (view.phase.empty() ? std::string{"idle"} : view.phase))
           << " // " << side_name(view) << " to move";
    return status.str();
}

[[nodiscard]] std::string display_move(
    const std::optional<std::string>& move) {
    return move.has_value() ? *move : "--";
}

void append_piece(std::ostream& output,
                  const char piece,
                  const std::string_view square,
                  const int file,
                  const int rank,
                  const bool ghost) {
    const bool white = piece >= 'A' && piece <= 'Z';
    const char letter = white ? piece : static_cast<char>(piece - 'a' + 'A');
    const int centre_x = board_left + file * square_size + square_size / 2;
    const int centre_y =
        board_top + (8 - rank) * square_size + square_size / 2;

    output << "    <g class=\"piece";
    if (ghost) {
        output << " candidate-ghost";
    }
    output << "\" data-role=\"piece\" data-square=\"" << square
           << "\" data-piece=\"" << piece << "\">\n"
           << "      <circle class=\"piece-disc "
           << (white ? "white-piece" : "black-piece") << "\" cx=\""
           << centre_x << "\" cy=\"" << centre_y << "\" r=\"27\"/>\n"
           << "      <text class=\"piece-letter "
           << (white ? "white-letter" : "black-letter") << "\" x=\""
           << centre_x << "\" y=\"" << centre_y + 13
           << "\" text-anchor=\"middle\">" << letter << "</text>\n"
           << "    </g>\n";
}

void append_overlay(std::ostream& output,
                    const std::string_view kind,
                    const std::string_view square) {
    const int file = square[0] - 'a';
    const int rank = square[1] - '0';
    const int x = board_left + file * square_size;
    const int y = board_top + (8 - rank) * square_size;
    output << "    <rect class=\"" << kind << "\" data-overlay=\"" << kind
           << "\" data-square=\"" << square << "\" x=\"" << x
           << "\" y=\"" << y << "\" width=\"" << square_size
           << "\" height=\"" << square_size << "\"/>\n";
}

void write_all(const int descriptor, const std::string_view content) {
    std::size_t written = 0;
    while (written < content.size()) {
        const auto count = ::write(descriptor, content.data() + written,
                                   content.size() - written);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw std::system_error(errno, std::generic_category(),
                                    "write SVG temporary file");
        }
        if (count == 0) {
            throw std::runtime_error("SVG write made no progress");
        }
        written += static_cast<std::size_t>(count);
    }
}

void sync_descriptor(const int descriptor, const std::string_view subject) {
    while (::fsync(descriptor) != 0) {
        if (errno == EINTR) {
            continue;
        }
        throw std::system_error(errno, std::generic_category(),
                                "sync " + std::string(subject));
    }
}

[[nodiscard]] int close_on_exec_flag() noexcept {
#ifdef O_CLOEXEC
    return O_CLOEXEC;
#else
    return 0;
#endif
}

[[nodiscard]] int no_follow_flag() noexcept {
#ifdef O_NOFOLLOW
    return O_NOFOLLOW;
#else
    return 0;
#endif
}

[[nodiscard]] int directory_flag() noexcept {
#ifdef O_DIRECTORY
    return O_DIRECTORY;
#else
    return 0;
#endif
}

void validate_output_entry(const int directory,
                           const std::string& filename) {
    struct stat status {};
    if (::fstatat(directory, filename.c_str(), &status,
                  AT_SYMLINK_NOFOLLOW) == 0) {
        if (S_ISLNK(status.st_mode)) {
            throw std::runtime_error("SVG output path is a symbolic link");
        }
        if (!S_ISREG(status.st_mode)) {
            throw std::runtime_error("SVG output path is not a regular file");
        }
        return;
    }
    if (errno != ENOENT) {
        throw std::system_error(errno, std::generic_category(),
                                "inspect SVG output path");
    }
}

void atomic_write(const std::filesystem::path& path,
                  const std::string_view content) {
    if (path.empty() || path.native().find('\0') != std::string::npos) {
        throw std::invalid_argument("SVG output path is empty or invalid");
    }
    const std::filesystem::path filename_path = path.filename();
    const std::string filename = filename_path.string();
    if (filename.empty() || filename == "." || filename == "..") {
        throw std::invalid_argument("SVG output path needs a filename");
    }

    const auto parent = path.parent_path().empty() ? std::filesystem::path{"."}
                                                   : path.parent_path();
    const int directory = ::open(parent.c_str(),
                                 O_RDONLY | close_on_exec_flag() |
                                     directory_flag());
    if (directory < 0) {
        throw std::system_error(errno, std::generic_category(),
                                "open SVG output directory");
    }

    int descriptor = -1;
    std::string temporary;
    bool renamed = false;
    try {
        struct stat directory_status {};
        if (::fstat(directory, &directory_status) != 0) {
            throw std::system_error(errno, std::generic_category(),
                                    "inspect SVG output directory");
        }
        if (!S_ISDIR(directory_status.st_mode)) {
            throw std::runtime_error("SVG output parent is not a directory");
        }
        validate_output_entry(directory, filename);

        static std::atomic<std::uint64_t> nonce{0};
        for (int attempt = 0; attempt < 128 && descriptor < 0; ++attempt) {
            temporary = ".rook-svg-" +
                        std::to_string(static_cast<long long>(::getpid())) +
                        '-' + std::to_string(nonce.fetch_add(1)) + ".tmp";
            descriptor = ::openat(directory, temporary.c_str(),
                                  O_WRONLY | O_CREAT | O_EXCL |
                                      close_on_exec_flag() | no_follow_flag(),
                                  S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH);
            if (descriptor < 0 && errno != EEXIST) {
                throw std::system_error(errno, std::generic_category(),
                                        "open SVG temporary file");
            }
        }
        if (descriptor < 0) {
            throw std::runtime_error("cannot create a unique SVG temporary file");
        }

        write_all(descriptor, content);
        sync_descriptor(descriptor, "SVG temporary file");
        if (::close(descriptor) != 0) {
            const int error = errno;
            descriptor = -1;
            throw std::system_error(error, std::generic_category(),
                                    "close SVG temporary file");
        }
        descriptor = -1;

        validate_output_entry(directory, filename);
        if (::renameat(directory, temporary.c_str(), directory,
                       filename.c_str()) != 0) {
            throw std::system_error(errno, std::generic_category(),
                                    "replace SVG output file");
        }
        renamed = true;

        while (::fsync(directory) != 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EINVAL || errno == ENOTSUP) {
                break;
            }
            throw std::system_error(errno, std::generic_category(),
                                    "sync SVG output directory");
        }
    } catch (...) {
        if (descriptor >= 0) {
            static_cast<void>(::close(descriptor));
        }
        if (!temporary.empty() && !renamed) {
            static_cast<void>(::unlinkat(directory, temporary.c_str(), 0));
        }
        static_cast<void>(::close(directory));
        throw;
    }
    static_cast<void>(::close(directory));
}

}  // namespace

std::string SvgBoardRenderer::render(const ViewModel& view) const {
    std::ostringstream output;
    output.imbue(std::locale::classic());

    const std::string title = display_title(view);
    const std::string status = display_status(view);
    const auto last_move = move_squares(view.last_move);
    const auto candidate = move_squares(view.candidate_move);

    std::string description = title + ". " + status + ". Position FEN: " +
                              view.position.fen() + ". Last move: " +
                              display_move(view.last_move) + ". Candidate: " +
                              display_move(view.candidate_move);
    if (view.candidate_move.has_value()) {
        description += " (ungraded)";
    }
    description += '.';

    output << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
           << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\""
           << canvas_width << "\" height=\"" << canvas_height
           << "\" viewBox=\"0 0 " << canvas_width << ' ' << canvas_height
           << "\" role=\"img\" aria-labelledby=\"rook-svg-title "
              "rook-svg-description\">\n"
           << "  <title id=\"rook-svg-title\">" << xml_escape(title)
           << "</title>\n"
           << "  <desc id=\"rook-svg-description\">"
           << xml_escape(description) << "</desc>\n"
           << "  <style>\n"
           << "    .frame { fill: #eee6cf; }\n"
           << "    .square.light { fill: #d8c9a7; }\n"
           << "    .square.dark { fill: #59614b; }\n"
           << "    .board-border { fill: none; stroke: #171717; stroke-width: 4; }\n"
           << "    .last-move { fill: none; stroke: #f2b632; stroke-width: 8; }\n"
           << "    .candidate { fill: none; stroke: #12627a; stroke-width: 6; "
              "stroke-dasharray: 12 8; }\n"
           << "    .piece-disc { stroke-width: 3; }\n"
           << "    .white-piece { fill: #fff9e8; stroke: #171717; }\n"
           << "    .black-piece { fill: #171717; stroke: #fff9e8; }\n"
           << "    .piece-letter { font-family: monospace; font-size: 38px; "
              "font-weight: bold; }\n"
           << "    .white-letter { fill: #171717; }\n"
           << "    .black-letter { fill: #fff9e8; }\n"
           << "    .candidate-ghost { opacity: 0.58; }\n"
           << "    .heading { fill: #171717; font-family: monospace; "
              "font-size: 22px; font-weight: bold; }\n"
           << "    .status { fill: #30352d; font-family: monospace; "
              "font-size: 15px; }\n"
           << "    .coordinate { fill: #171717; font-family: monospace; "
              "font-size: 15px; font-weight: bold; }\n"
           << "    .move-status { fill: #171717; font-family: monospace; "
              "font-size: 16px; }\n"
           << "  </style>\n"
           << "  <rect class=\"frame\" width=\"" << canvas_width
           << "\" height=\"" << canvas_height << "\"/>\n"
           << "  <text class=\"heading\" x=\"40\" y=\"32\">"
           << xml_escape(title) << "</text>\n"
           << "  <text class=\"status\" x=\"40\" y=\"60\">"
           << xml_escape(status) << "</text>\n";

    output << "  <g id=\"board\" aria-hidden=\"true\">\n";
    for (int rank = 8; rank >= 1; --rank) {
        for (int file = 0; file < 8; ++file) {
            const std::string square = square_name(file, rank);
            const bool dark = ((file + rank) % 2) != 0;
            output << "    <rect class=\"square "
                   << (dark ? "dark" : "light") << "\" data-square=\""
                   << square << "\" x=\"" << board_left + file * square_size
                   << "\" y=\"" << board_top + (8 - rank) * square_size
                   << "\" width=\"" << square_size << "\" height=\""
                   << square_size << "\"/>\n";
        }
    }

    if (last_move.has_value()) {
        append_overlay(output, "last-move", last_move->from);
        append_overlay(output, "last-move", last_move->to);
    }
    if (candidate.has_value()) {
        append_overlay(output, "candidate", candidate->to);
    }

    char ghost_piece = '.';
    if (candidate.has_value()) {
        ghost_piece = view.position.piece_at(candidate->from);
    }
    for (int rank = 8; rank >= 1; --rank) {
        for (int file = 0; file < 8; ++file) {
            const std::string square = square_name(file, rank);
            const bool ghost = candidate.has_value() &&
                               candidate->to == square && ghost_piece != '.';
            const char piece =
                ghost ? ghost_piece : view.position.piece_at(file, rank);
            if (piece != '.') {
                append_piece(output, piece, square, file, rank, ghost);
            }
        }
    }

    output << "    <rect class=\"board-border\" x=\"" << board_left
           << "\" y=\"" << board_top << "\" width=\"" << board_size
           << "\" height=\"" << board_size << "\"/>\n"
           << "  </g>\n";

    for (int file = 0; file < 8; ++file) {
        const int x = board_left + file * square_size + square_size / 2;
        const char name = static_cast<char>('a' + file);
        output << "  <text class=\"coordinate\" x=\"" << x
               << "\" y=\"86\" text-anchor=\"middle\">" << name
               << "</text>\n"
               << "  <text class=\"coordinate\" x=\"" << x
               << "\" y=\"760\" text-anchor=\"middle\">" << name
               << "</text>\n";
    }
    for (int rank = 8; rank >= 1; --rank) {
        const int y = board_top + (8 - rank) * square_size + square_size / 2 + 5;
        output << "  <text class=\"coordinate\" x=\"22\" y=\"" << y
               << "\" text-anchor=\"middle\">" << rank << "</text>\n"
               << "  <text class=\"coordinate\" x=\"698\" y=\"" << y
               << "\" text-anchor=\"middle\">" << rank << "</text>\n";
    }

    output << "  <text class=\"move-status\" x=\"40\" y=\"804\">LAST MOVE  "
           << xml_escape(display_move(view.last_move)) << "</text>\n"
           << "  <text class=\"move-status\" x=\"40\" y=\"832\">CANDIDATE  "
           << xml_escape(display_move(view.candidate_move));
    if (view.candidate_move.has_value()) {
        output << "  //  UNGRADED";
    }
    output << "</text>\n"
           << "  <script type=\"application/ecmascript\"><![CDATA[\n"
           << "    window[\"setTimeout\"](function () { "
              "window.location.reload(); }, 1000);\n"
           << "  ]]></script>\n"
           << "</svg>\n";
    return output.str();
}

void SvgBoardRenderer::draw(const ViewModel& view,
                            std::ostream& output) const {
    output << render(view);
}

void SvgBoardRenderer::write(const ViewModel& view,
                             const std::filesystem::path& path) const {
    atomic_write(path, render(view));
}

}  // namespace rook
