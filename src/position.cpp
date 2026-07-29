#include "rook/position.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rook {

namespace {

constexpr std::string_view initial_fen =
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

constexpr bool inside(const int file, const int rank) noexcept {
    return file >= 0 && file < 8 && rank >= 0 && rank < 8;
}

constexpr int square_index(const int file, const int rank) noexcept {
    return rank * 8 + file;
}

constexpr int file_of(const int square) noexcept { return square % 8; }

constexpr int rank_of(const int square) noexcept { return square / 8; }

constexpr Colour opposite(const Colour colour) noexcept {
    return colour == Colour::white ? Colour::black : Colour::white;
}

constexpr bool is_piece(const char piece) noexcept {
    switch (piece) {
    case 'P':
    case 'N':
    case 'B':
    case 'R':
    case 'Q':
    case 'K':
    case 'p':
    case 'n':
    case 'b':
    case 'r':
    case 'q':
    case 'k':
        return true;
    default:
        return false;
    }
}

constexpr bool is_white_piece(const char piece) noexcept {
    return piece >= 'A' && piece <= 'Z';
}

constexpr Colour colour_of(const char piece) noexcept {
    return is_white_piece(piece) ? Colour::white : Colour::black;
}

constexpr char lower_piece(const char piece) noexcept {
    return is_white_piece(piece) ? static_cast<char>(piece - 'A' + 'a') : piece;
}

constexpr PieceType piece_type(const char piece) noexcept {
    switch (lower_piece(piece)) {
    case 'p':
        return PieceType::pawn;
    case 'n':
        return PieceType::knight;
    case 'b':
        return PieceType::bishop;
    case 'r':
        return PieceType::rook;
    case 'q':
        return PieceType::queen;
    case 'k':
        return PieceType::king;
    default:
        return PieceType::none;
    }
}

constexpr char promotion_letter(const PieceType promotion) {
    switch (promotion) {
    case PieceType::queen:
        return 'q';
    case PieceType::rook:
        return 'r';
    case PieceType::bishop:
        return 'b';
    case PieceType::knight:
        return 'n';
    default:
        throw std::invalid_argument("promotion must be queen, rook, bishop, or knight");
    }
}

constexpr char san_piece_letter(const PieceType type) {
    switch (type) {
    case PieceType::knight:
        return 'N';
    case PieceType::bishop:
        return 'B';
    case PieceType::rook:
        return 'R';
    case PieceType::queen:
        return 'Q';
    case PieceType::king:
        return 'K';
    default:
        throw std::invalid_argument("pawn and empty squares have no SAN piece letter");
    }
}

int parse_square(const std::string_view text) {
    if (text.size() != 2 || text[0] < 'a' || text[0] > 'h' || text[1] < '1' ||
        text[1] > '8') {
        throw std::invalid_argument("invalid square: " + std::string(text));
    }
    return square_index(text[0] - 'a', text[1] - '1');
}

std::string square_name(const int square) {
    if (square < 0 || square >= 64) {
        throw std::out_of_range("square outside chess board");
    }
    std::string name(2, ' ');
    name[0] = static_cast<char>('a' + file_of(square));
    name[1] = static_cast<char>('1' + rank_of(square));
    return name;
}

std::uint64_t parse_counter(const std::string_view text, const std::string_view name,
                            const bool may_be_zero) {
    if (text.empty()) {
        throw std::invalid_argument("FEN " + std::string(name) + " is empty");
    }
    std::uint64_t value = 0;
    const auto [end, error] =
        std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() ||
        (!may_be_zero && value == 0)) {
        throw std::invalid_argument("invalid FEN " + std::string(name));
    }
    return value;
}

std::string trim_san(const std::string_view input) {
    constexpr std::string_view whitespace = " \t\r\n";
    const auto first = input.find_first_not_of(whitespace);
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = input.find_last_not_of(whitespace);
    std::string text(input.substr(first, last - first + 1));
    while (!text.empty() && (text.back() == '!' || text.back() == '?')) {
        text.pop_back();
    }
    for (char& character : text) {
        if (character == '0') {
            character = 'O';
        }
    }
    return text;
}

} // namespace

Move::Move(const int from, const int to, const PieceType promotion)
    : from_(from), to_(to), promotion_(promotion) {
    if (from < 0 || from >= 64 || to < 0 || to >= 64 || from == to) {
        throw std::invalid_argument("move squares must be distinct squares on the board");
    }
    if (promotion != PieceType::none && promotion != PieceType::queen &&
        promotion != PieceType::rook && promotion != PieceType::bishop &&
        promotion != PieceType::knight) {
        throw std::invalid_argument("invalid promotion piece");
    }
}

Move Move::from_uci(const std::string_view text) {
    if (text.size() != 4 && text.size() != 5) {
        throw std::invalid_argument("UCI move must look like e2e4 or e7e8q");
    }
    PieceType promotion = PieceType::none;
    if (text.size() == 5) {
        switch (text[4]) {
        case 'q':
            promotion = PieceType::queen;
            break;
        case 'r':
            promotion = PieceType::rook;
            break;
        case 'b':
            promotion = PieceType::bishop;
            break;
        case 'n':
            promotion = PieceType::knight;
            break;
        default:
            throw std::invalid_argument("UCI promotion must be q, r, b, or n");
        }
    }
    return {parse_square(text.substr(0, 2)), parse_square(text.substr(2, 2)), promotion};
}

std::string Move::uci() const {
    std::string text = square_name(from_) + square_name(to_);
    if (promotion_ != PieceType::none) {
        text.push_back(promotion_letter(promotion_));
    }
    return text;
}

Position::Position(EmptyTag) { squares_.fill('.'); }

Position::Position() : Position(EmptyTag{}) { *this = from_fen(initial_fen); }

Position Position::initial() { return Position{}; }

Position Position::from_fen(const std::string_view fen_text) {
    if (fen_text.empty() || fen_text.front() == ' ' || fen_text.back() == ' ' ||
        std::count(fen_text.begin(), fen_text.end(), ' ') != 5 ||
        fen_text.find_first_of("\t\r\n\v\f") != std::string_view::npos) {
        throw std::invalid_argument(
            "FEN fields must be separated by single spaces");
    }
    std::istringstream input{std::string(fen_text)};
    input.imbue(std::locale::classic());

    std::array<std::string, 6> fields;
    for (auto& field : fields) {
        if (!(input >> field)) {
            throw std::invalid_argument("FEN must contain six fields");
        }
    }
    std::string extra;
    if (input >> extra) {
        throw std::invalid_argument("FEN must contain exactly six fields");
    }

    Position position{EmptyTag{}};
    int rank = 7;
    int file = 0;
    int separators = 0;
    int white_kings = 0;
    int black_kings = 0;

    for (const char token : fields[0]) {
        if (token == '/') {
            if (file != 8 || rank == 0) {
                throw std::invalid_argument("invalid FEN rank");
            }
            --rank;
            file = 0;
            ++separators;
            continue;
        }
        if (token >= '1' && token <= '8') {
            file += token - '0';
            if (file > 8) {
                throw std::invalid_argument("FEN rank contains more than eight squares");
            }
            continue;
        }
        if (!is_piece(token) || file >= 8) {
            throw std::invalid_argument("invalid FEN piece placement");
        }
        if ((rank == 0 || rank == 7) && lower_piece(token) == 'p') {
            throw std::invalid_argument("FEN places a pawn on its promotion rank");
        }
        position.squares_[static_cast<std::size_t>(square_index(file, rank))] = token;
        ++file;
        if (is_white_piece(token)) {
            white_kings += token == 'K' ? 1 : 0;
        } else {
            black_kings += token == 'k' ? 1 : 0;
        }
    }
    if (rank != 0 || file != 8 || separators != 7) {
        throw std::invalid_argument("FEN does not describe eight complete ranks");
    }
    if (white_kings != 1 || black_kings != 1) {
        throw std::invalid_argument("FEN must contain one king of each colour");
    }

    if (fields[1] == "w") {
        position.side_to_move_ = Colour::white;
    } else if (fields[1] == "b") {
        position.side_to_move_ = Colour::black;
    } else {
        throw std::invalid_argument("FEN active colour must be w or b");
    }

    if (fields[2] != "-") {
        if (fields[2].empty()) {
            throw std::invalid_argument("FEN castling field is empty");
        }
        for (const char right : fields[2]) {
            std::uint8_t bit = 0;
            switch (right) {
            case 'K':
                bit = white_king_side;
                break;
            case 'Q':
                bit = white_queen_side;
                break;
            case 'k':
                bit = black_king_side;
                break;
            case 'q':
                bit = black_queen_side;
                break;
            default:
                throw std::invalid_argument("invalid FEN castling right");
            }
            if ((position.castling_ & bit) != 0U) {
                throw std::invalid_argument("duplicate FEN castling right");
            }
            position.castling_ = static_cast<std::uint8_t>(position.castling_ | bit);
        }
    }

    position.halfmove_clock_ = parse_counter(fields[4], "halfmove clock", true);
    position.fullmove_number_ = parse_counter(fields[5], "fullmove number", false);

    if (fields[3] != "-") {
        position.en_passant_ = parse_square(fields[3]);
        const int expected_rank =
            position.side_to_move_ == Colour::white ? 5 : 2;
        if (rank_of(position.en_passant_) != expected_rank) {
            throw std::invalid_argument("FEN en-passant square is on the wrong rank");
        }
        if (position.squares_[static_cast<std::size_t>(position.en_passant_)] != '.') {
            throw std::invalid_argument("FEN en-passant target is occupied");
        }
        const int pawn_square = position.en_passant_ +
                                (position.side_to_move_ == Colour::white ? -8 : 8);
        const int origin_square = position.en_passant_ +
                                  (position.side_to_move_ == Colour::white ? 8 : -8);
        const char expected_pawn =
            position.side_to_move_ == Colour::white ? 'p' : 'P';
        if (position.squares_[static_cast<std::size_t>(pawn_square)] != expected_pawn ||
            position.squares_[static_cast<std::size_t>(origin_square)] != '.') {
            throw std::invalid_argument("FEN en-passant square has no preceding double pawn move");
        }
    }

    const auto require_piece = [&](const std::uint8_t right, const int king_square_value,
                                   const char king, const int rook_square,
                                   const char rook) {
        if ((position.castling_ & right) != 0U &&
            (position.squares_[static_cast<std::size_t>(king_square_value)] != king ||
             position.squares_[static_cast<std::size_t>(rook_square)] != rook)) {
            throw std::invalid_argument("FEN castling right lacks its king or rook");
        }
    };
    require_piece(white_king_side, 4, 'K', 7, 'R');
    require_piece(white_queen_side, 4, 'K', 0, 'R');
    require_piece(black_king_side, 60, 'k', 63, 'r');
    require_piece(black_queen_side, 60, 'k', 56, 'r');

    const bool white_in_check = position.in_check(Colour::white);
    const bool black_in_check = position.in_check(Colour::black);
    if (white_in_check && black_in_check) {
        throw std::invalid_argument("FEN leaves both kings in check");
    }
    if (position.in_check(opposite(position.side_to_move_))) {
        throw std::invalid_argument("FEN leaves the side that just moved in check");
    }

    return position;
}

std::string Position::fen() const {
    std::string text;
    for (int rank = 7; rank >= 0; --rank) {
        int empty = 0;
        for (int file = 0; file < 8; ++file) {
            const char piece =
                squares_[static_cast<std::size_t>(square_index(file, rank))];
            if (piece == '.') {
                ++empty;
                continue;
            }
            if (empty != 0) {
                text.push_back(static_cast<char>('0' + empty));
                empty = 0;
            }
            text.push_back(piece);
        }
        if (empty != 0) {
            text.push_back(static_cast<char>('0' + empty));
        }
        if (rank != 0) {
            text.push_back('/');
        }
    }
    text += side_to_move_ == Colour::white ? " w " : " b ";
    text += castling_rights();
    text.push_back(' ');
    const auto en_passant = en_passant_square();
    text += en_passant ? *en_passant : "-";
    text.push_back(' ');
    text += std::to_string(halfmove_clock_);
    text.push_back(' ');
    text += std::to_string(fullmove_number_);
    return text;
}

char Position::piece_at(const int file, const int rank) const {
    if (file < 0 || file >= 8 || rank < 1 || rank > 8) {
        throw std::out_of_range("board coordinate outside 8x8 board");
    }
    return squares_[static_cast<std::size_t>(square_index(file, rank - 1))];
}

char Position::piece_at(const std::string_view square) const {
    return squares_[static_cast<std::size_t>(parse_square(square))];
}

std::string Position::castling_rights() const {
    std::string rights;
    if ((castling_ & white_king_side) != 0U) {
        rights.push_back('K');
    }
    if ((castling_ & white_queen_side) != 0U) {
        rights.push_back('Q');
    }
    if ((castling_ & black_king_side) != 0U) {
        rights.push_back('k');
    }
    if ((castling_ & black_queen_side) != 0U) {
        rights.push_back('q');
    }
    return rights.empty() ? "-" : rights;
}

std::optional<std::string> Position::en_passant_square() const {
    if (en_passant_ < 0) {
        return std::nullopt;
    }
    return square_name(en_passant_);
}

bool Position::is_square_attacked(const int square, const Colour by_colour) const {
    const int file = file_of(square);
    const int rank = rank_of(square);
    const char pawn = by_colour == Colour::white ? 'P' : 'p';
    const int pawn_source_rank = rank + (by_colour == Colour::white ? -1 : 1);
    for (const int file_delta : {-1, 1}) {
        const int source_file = file + file_delta;
        if (inside(source_file, pawn_source_rank) &&
            squares_[static_cast<std::size_t>(
                square_index(source_file, pawn_source_rank))] == pawn) {
            return true;
        }
    }

    constexpr std::array<std::pair<int, int>, 8> knight_steps{{
        {-2, -1}, {-2, 1}, {-1, -2}, {-1, 2},
        {1, -2},  {1, 2},  {2, -1},  {2, 1},
    }};
    const char knight = by_colour == Colour::white ? 'N' : 'n';
    for (const auto [file_delta, rank_delta] : knight_steps) {
        const int source_file = file + file_delta;
        const int source_rank = rank + rank_delta;
        if (inside(source_file, source_rank) &&
            squares_[static_cast<std::size_t>(square_index(source_file, source_rank))] ==
                knight) {
            return true;
        }
    }

    const char king = by_colour == Colour::white ? 'K' : 'k';
    for (int file_delta = -1; file_delta <= 1; ++file_delta) {
        for (int rank_delta = -1; rank_delta <= 1; ++rank_delta) {
            if (file_delta == 0 && rank_delta == 0) {
                continue;
            }
            const int source_file = file + file_delta;
            const int source_rank = rank + rank_delta;
            if (inside(source_file, source_rank) &&
                squares_[static_cast<std::size_t>(
                    square_index(source_file, source_rank))] == king) {
                return true;
            }
        }
    }

    constexpr std::array<std::pair<int, int>, 4> diagonal_directions{{
        {-1, -1}, {-1, 1}, {1, -1}, {1, 1},
    }};
    constexpr std::array<std::pair<int, int>, 4> straight_directions{{
        {-1, 0}, {1, 0}, {0, -1}, {0, 1},
    }};
    const char bishop = by_colour == Colour::white ? 'B' : 'b';
    const char rook = by_colour == Colour::white ? 'R' : 'r';
    const char queen = by_colour == Colour::white ? 'Q' : 'q';

    const auto ray_attacked = [&](const auto& directions, const char attacker) {
        for (const auto [file_delta, rank_delta] : directions) {
            int source_file = file + file_delta;
            int source_rank = rank + rank_delta;
            while (inside(source_file, source_rank)) {
                const char piece = squares_[static_cast<std::size_t>(
                    square_index(source_file, source_rank))];
                if (piece != '.') {
                    if (piece == attacker || piece == queen) {
                        return true;
                    }
                    break;
                }
                source_file += file_delta;
                source_rank += rank_delta;
            }
        }
        return false;
    };
    return ray_attacked(diagonal_directions, bishop) ||
           ray_attacked(straight_directions, rook);
}

int Position::king_square(const Colour colour) const {
    const char king = colour == Colour::white ? 'K' : 'k';
    const auto found = std::find(squares_.begin(), squares_.end(), king);
    if (found == squares_.end()) {
        throw std::logic_error("position has no king");
    }
    return static_cast<int>(std::distance(squares_.begin(), found));
}

bool Position::in_check() const { return in_check(side_to_move_); }

bool Position::in_check(const Colour colour) const {
    return is_square_attacked(king_square(colour), opposite(colour));
}

std::vector<Move> Position::pseudo_legal_moves() const {
    std::vector<Move> moves;
    moves.reserve(64);

    const auto add_pawn_move = [&](const int from, const int to) {
        const int destination_rank = rank_of(to);
        if (destination_rank == 0 || destination_rank == 7) {
            moves.emplace_back(from, to, PieceType::queen);
            moves.emplace_back(from, to, PieceType::rook);
            moves.emplace_back(from, to, PieceType::bishop);
            moves.emplace_back(from, to, PieceType::knight);
        } else {
            moves.emplace_back(from, to);
        }
    };

    for (int from = 0; from < 64; ++from) {
        const char piece = squares_[static_cast<std::size_t>(from)];
        if (piece == '.' || colour_of(piece) != side_to_move_) {
            continue;
        }
        const int file = file_of(from);
        const int rank = rank_of(from);

        if (piece_type(piece) == PieceType::pawn) {
            const int direction = side_to_move_ == Colour::white ? 1 : -1;
            const int starting_rank = side_to_move_ == Colour::white ? 1 : 6;
            const int next_rank = rank + direction;
            if (inside(file, next_rank)) {
                const int one_step = square_index(file, next_rank);
                if (squares_[static_cast<std::size_t>(one_step)] == '.') {
                    add_pawn_move(from, one_step);
                    const int double_rank = rank + 2 * direction;
                    if (rank == starting_rank) {
                        const int two_steps = square_index(file, double_rank);
                        if (squares_[static_cast<std::size_t>(two_steps)] == '.') {
                            moves.emplace_back(from, two_steps);
                        }
                    }
                }
                for (const int file_delta : {-1, 1}) {
                    const int target_file = file + file_delta;
                    if (!inside(target_file, next_rank)) {
                        continue;
                    }
                    const int to = square_index(target_file, next_rank);
                    const char target = squares_[static_cast<std::size_t>(to)];
                    const bool ordinary_capture =
                        target != '.' && colour_of(target) != side_to_move_ &&
                        piece_type(target) != PieceType::king;
                    const bool en_passant_capture =
                        to == en_passant_ && target == '.';
                    if (ordinary_capture || en_passant_capture) {
                        add_pawn_move(from, to);
                    }
                }
            }
            continue;
        }

        if (piece_type(piece) == PieceType::knight) {
            constexpr std::array<std::pair<int, int>, 8> steps{{
                {-2, -1}, {-2, 1}, {-1, -2}, {-1, 2},
                {1, -2},  {1, 2},  {2, -1},  {2, 1},
            }};
            for (const auto [file_delta, rank_delta] : steps) {
                const int target_file = file + file_delta;
                const int target_rank = rank + rank_delta;
                if (!inside(target_file, target_rank)) {
                    continue;
                }
                const int to = square_index(target_file, target_rank);
                const char target = squares_[static_cast<std::size_t>(to)];
                if (target == '.' ||
                    (colour_of(target) != side_to_move_ &&
                     piece_type(target) != PieceType::king)) {
                    moves.emplace_back(from, to);
                }
            }
            continue;
        }

        const auto add_sliding_moves = [&](const auto& directions) {
            for (const auto [file_delta, rank_delta] : directions) {
                int target_file = file + file_delta;
                int target_rank = rank + rank_delta;
                while (inside(target_file, target_rank)) {
                    const int to = square_index(target_file, target_rank);
                    const char target = squares_[static_cast<std::size_t>(to)];
                    if (target == '.') {
                        moves.emplace_back(from, to);
                    } else {
                        if (colour_of(target) != side_to_move_ &&
                            piece_type(target) != PieceType::king) {
                            moves.emplace_back(from, to);
                        }
                        break;
                    }
                    target_file += file_delta;
                    target_rank += rank_delta;
                }
            }
        };

        constexpr std::array<std::pair<int, int>, 4> diagonal_directions{{
            {-1, -1}, {-1, 1}, {1, -1}, {1, 1},
        }};
        constexpr std::array<std::pair<int, int>, 4> straight_directions{{
            {-1, 0}, {1, 0}, {0, -1}, {0, 1},
        }};
        const PieceType type = piece_type(piece);
        if (type == PieceType::bishop || type == PieceType::queen) {
            add_sliding_moves(diagonal_directions);
        }
        if (type == PieceType::rook || type == PieceType::queen) {
            add_sliding_moves(straight_directions);
        }
        if (type != PieceType::king) {
            continue;
        }

        for (int file_delta = -1; file_delta <= 1; ++file_delta) {
            for (int rank_delta = -1; rank_delta <= 1; ++rank_delta) {
                if (file_delta == 0 && rank_delta == 0) {
                    continue;
                }
                const int target_file = file + file_delta;
                const int target_rank = rank + rank_delta;
                if (!inside(target_file, target_rank)) {
                    continue;
                }
                const int to = square_index(target_file, target_rank);
                const char target = squares_[static_cast<std::size_t>(to)];
                if (target == '.' ||
                    (colour_of(target) != side_to_move_ &&
                     piece_type(target) != PieceType::king)) {
                    moves.emplace_back(from, to);
                }
            }
        }

        const Colour enemy = opposite(side_to_move_);
        if (side_to_move_ == Colour::white && from == 4) {
            if ((castling_ & white_king_side) != 0U && squares_[5] == '.' &&
                squares_[6] == '.' && squares_[7] == 'R' &&
                !is_square_attacked(4, enemy) && !is_square_attacked(5, enemy) &&
                !is_square_attacked(6, enemy)) {
                moves.emplace_back(4, 6);
            }
            if ((castling_ & white_queen_side) != 0U && squares_[0] == 'R' &&
                squares_[1] == '.' && squares_[2] == '.' && squares_[3] == '.' &&
                !is_square_attacked(4, enemy) && !is_square_attacked(3, enemy) &&
                !is_square_attacked(2, enemy)) {
                moves.emplace_back(4, 2);
            }
        } else if (side_to_move_ == Colour::black && from == 60) {
            if ((castling_ & black_king_side) != 0U && squares_[61] == '.' &&
                squares_[62] == '.' && squares_[63] == 'r' &&
                !is_square_attacked(60, enemy) && !is_square_attacked(61, enemy) &&
                !is_square_attacked(62, enemy)) {
                moves.emplace_back(60, 62);
            }
            if ((castling_ & black_queen_side) != 0U && squares_[56] == 'r' &&
                squares_[57] == '.' && squares_[58] == '.' && squares_[59] == '.' &&
                !is_square_attacked(60, enemy) && !is_square_attacked(59, enemy) &&
                !is_square_attacked(58, enemy)) {
                moves.emplace_back(60, 58);
            }
        }
    }
    return moves;
}

Position Position::apply_unchecked(const Move& move) const {
    Position next = *this;
    const int from = move.from();
    const int to = move.to();
    const char moving = squares_[static_cast<std::size_t>(from)];
    char captured = squares_[static_cast<std::size_t>(to)];
    const Colour moving_colour = colour_of(moving);
    const PieceType moving_type = piece_type(moving);
    const bool pawn_move = moving_type == PieceType::pawn;
    const bool en_passant_capture =
        pawn_move && to == en_passant_ && captured == '.' && file_of(from) != file_of(to);

    next.squares_[static_cast<std::size_t>(from)] = '.';
    if (en_passant_capture) {
        const int captured_square = to + (moving_colour == Colour::white ? -8 : 8);
        captured = next.squares_[static_cast<std::size_t>(captured_square)];
        next.squares_[static_cast<std::size_t>(captured_square)] = '.';
    }

    char placed = moving;
    if (move.promotion() != PieceType::none) {
        placed = promotion_letter(move.promotion());
        if (moving_colour == Colour::white) {
            placed = static_cast<char>(placed - 'a' + 'A');
        }
    }
    next.squares_[static_cast<std::size_t>(to)] = placed;

    const auto clear_right = [&](const std::uint8_t right) {
        next.castling_ = static_cast<std::uint8_t>(next.castling_ &
                                                   static_cast<std::uint8_t>(~right));
    };
    if (moving_type == PieceType::king) {
        if (moving_colour == Colour::white) {
            clear_right(white_king_side);
            clear_right(white_queen_side);
        } else {
            clear_right(black_king_side);
            clear_right(black_queen_side);
        }
        if (from == 4 && to == 6) {
            next.squares_[5] = next.squares_[7];
            next.squares_[7] = '.';
        } else if (from == 4 && to == 2) {
            next.squares_[3] = next.squares_[0];
            next.squares_[0] = '.';
        } else if (from == 60 && to == 62) {
            next.squares_[61] = next.squares_[63];
            next.squares_[63] = '.';
        } else if (from == 60 && to == 58) {
            next.squares_[59] = next.squares_[56];
            next.squares_[56] = '.';
        }
    }
    if (moving_type == PieceType::rook) {
        if (from == 0) {
            clear_right(white_queen_side);
        } else if (from == 7) {
            clear_right(white_king_side);
        } else if (from == 56) {
            clear_right(black_queen_side);
        } else if (from == 63) {
            clear_right(black_king_side);
        }
    }
    if (captured == 'R') {
        if (to == 0) {
            clear_right(white_queen_side);
        } else if (to == 7) {
            clear_right(white_king_side);
        }
    } else if (captured == 'r') {
        if (to == 56) {
            clear_right(black_queen_side);
        } else if (to == 63) {
            clear_right(black_king_side);
        }
    }

    next.en_passant_ = -1;
    if (pawn_move && rank_of(to) - rank_of(from) == 2) {
        next.en_passant_ = from + 8;
    } else if (pawn_move && rank_of(from) - rank_of(to) == 2) {
        next.en_passant_ = from - 8;
    }

    if (pawn_move || captured != '.') {
        next.halfmove_clock_ = 0;
    } else if (next.halfmove_clock_ != std::numeric_limits<std::uint64_t>::max()) {
        ++next.halfmove_clock_;
    }
    if (moving_colour == Colour::black &&
        next.fullmove_number_ != std::numeric_limits<std::uint64_t>::max()) {
        ++next.fullmove_number_;
    }
    next.side_to_move_ = opposite(side_to_move_);
    return next;
}

std::vector<Move> Position::legal_moves() const {
    std::vector<Move> legal;
    const auto candidates = pseudo_legal_moves();
    legal.reserve(candidates.size());
    for (const auto& move : candidates) {
        const Position next = apply_unchecked(move);
        if (!next.in_check(side_to_move_)) {
            legal.push_back(move);
        }
    }
    return legal;
}

bool Position::is_legal(const Move& move) const {
    const auto moves = legal_moves();
    return std::find(moves.begin(), moves.end(), move) != moves.end();
}

Move Position::parse_uci(const std::string_view text) const {
    const Move move = Move::from_uci(text);
    if (!is_legal(move)) {
        throw std::invalid_argument("illegal move: " + std::string(text));
    }
    return move;
}

Position Position::play(const Move& move) const {
    if (!is_legal(move)) {
        throw std::invalid_argument("illegal move: " + move.uci());
    }
    return apply_unchecked(move);
}

Position Position::play_uci(const std::string_view text) const {
    return play(parse_uci(text));
}

bool Position::is_capture(const Move& move) const {
    if (squares_[static_cast<std::size_t>(move.to())] != '.') {
        return true;
    }
    const char moving = squares_[static_cast<std::size_t>(move.from())];
    return piece_type(moving) == PieceType::pawn && move.to() == en_passant_ &&
           file_of(move.from()) != file_of(move.to());
}

std::string Position::san(const Move& move) const {
    const auto moves = legal_moves();
    if (std::find(moves.begin(), moves.end(), move) == moves.end()) {
        throw std::invalid_argument("cannot format illegal move as SAN: " + move.uci());
    }

    const char moving = squares_[static_cast<std::size_t>(move.from())];
    const PieceType type = piece_type(moving);
    std::string text;
    if (type == PieceType::king && move.from() == 4 && move.to() == 6) {
        text = "O-O";
    } else if (type == PieceType::king && move.from() == 4 && move.to() == 2) {
        text = "O-O-O";
    } else if (type == PieceType::king && move.from() == 60 && move.to() == 62) {
        text = "O-O";
    } else if (type == PieceType::king && move.from() == 60 && move.to() == 58) {
        text = "O-O-O";
    } else {
        const bool capture = is_capture(move);
        if (type == PieceType::pawn) {
            if (capture) {
                text.push_back(static_cast<char>('a' + file_of(move.from())));
            }
        } else {
            text.push_back(san_piece_letter(type));
            bool competing_move = false;
            bool same_file = false;
            bool same_rank = false;
            for (const auto& alternative : moves) {
                if (alternative == move || alternative.to() != move.to()) {
                    continue;
                }
                const char alternative_piece =
                    squares_[static_cast<std::size_t>(alternative.from())];
                if (piece_type(alternative_piece) != type) {
                    continue;
                }
                competing_move = true;
                same_file = same_file || file_of(alternative.from()) == file_of(move.from());
                same_rank = same_rank || rank_of(alternative.from()) == rank_of(move.from());
            }
            if (competing_move) {
                if (!same_file) {
                    text.push_back(static_cast<char>('a' + file_of(move.from())));
                } else if (!same_rank) {
                    text.push_back(static_cast<char>('1' + rank_of(move.from())));
                } else {
                    text += square_name(move.from());
                }
            }
        }
        if (capture) {
            text.push_back('x');
        }
        text += square_name(move.to());
        if (move.promotion() != PieceType::none) {
            text.push_back('=');
            const char letter = promotion_letter(move.promotion());
            text.push_back(static_cast<char>(letter - 'a' + 'A'));
        }
    }

    const Position next = apply_unchecked(move);
    if (next.in_check()) {
        text.push_back(next.legal_moves().empty() ? '#' : '+');
    }
    return text;
}

Move Position::parse_san(const std::string_view input) const {
    const std::string text = trim_san(input);
    if (text.empty()) {
        throw std::invalid_argument("SAN move is empty");
    }
    const auto moves = legal_moves();
    for (const auto& move : moves) {
        if (san(move) == text) {
            return move;
        }
    }
    throw std::invalid_argument("invalid or illegal SAN move: " + text);
}

Position Position::play_san(const std::string_view text) const {
    return play(parse_san(text));
}

bool Position::is_checkmate() const { return in_check() && legal_moves().empty(); }

bool Position::is_stalemate() const { return !in_check() && legal_moves().empty(); }

bool Position::is_insufficient_material() const noexcept {
    int minor_pieces = 0;
    int knights = 0;
    int bishop_square_colour = -1;
    for (int square = 0; square < 64; ++square) {
        const PieceType type = piece_type(squares_[static_cast<std::size_t>(square)]);
        if (type == PieceType::pawn || type == PieceType::rook ||
            type == PieceType::queen) {
            return false;
        }
        if (type == PieceType::knight) {
            ++minor_pieces;
            ++knights;
        } else if (type == PieceType::bishop) {
            ++minor_pieces;
            const int colour = (file_of(square) + rank_of(square)) % 2;
            if (bishop_square_colour < 0) {
                bishop_square_colour = colour;
            } else if (bishop_square_colour != colour) {
                return false;
            }
        }
    }
    if (minor_pieces <= 1) {
        return true;
    }
    return knights == 0;
}

std::uint64_t Position::perft(const unsigned depth) const {
    if (depth == 0) {
        return 1;
    }
    std::uint64_t nodes = 0;
    for (const auto& move : legal_moves()) {
        nodes += apply_unchecked(move).perft(depth - 1);
    }
    return nodes;
}

} // namespace rook
