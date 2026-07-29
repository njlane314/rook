#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rook {

enum class Colour {
    white,
    black,
};

enum class PieceType {
    none,
    pawn,
    knight,
    bishop,
    rook,
    queen,
    king,
};

class Move {
  public:
    Move(int from, int to, PieceType promotion = PieceType::none);

    [[nodiscard]] static Move from_uci(std::string_view text);

    [[nodiscard]] int from() const noexcept { return from_; }
    [[nodiscard]] int to() const noexcept { return to_; }
    [[nodiscard]] PieceType promotion() const noexcept { return promotion_; }
    [[nodiscard]] std::string uci() const;

    friend bool operator==(const Move&, const Move&) = default;

  private:
    int from_ = 0;
    int to_ = 0;
    PieceType promotion_ = PieceType::none;
};

class Position {
  public:
    Position();

    [[nodiscard]] static Position initial();
    [[nodiscard]] static Position from_fen(std::string_view fen);

    [[nodiscard]] std::string fen() const;
    [[nodiscard]] char piece_at(int file, int rank) const;
    [[nodiscard]] char piece_at(std::string_view square) const;
    [[nodiscard]] Colour side_to_move() const noexcept { return side_to_move_; }
    [[nodiscard]] std::string castling_rights() const;
    [[nodiscard]] std::optional<std::string> en_passant_square() const;
    [[nodiscard]] std::uint64_t halfmove_clock() const noexcept {
        return halfmove_clock_;
    }
    [[nodiscard]] std::uint64_t fullmove_number() const noexcept {
        return fullmove_number_;
    }

    [[nodiscard]] bool in_check() const;
    [[nodiscard]] bool in_check(Colour colour) const;
    [[nodiscard]] std::vector<Move> legal_moves() const;
    [[nodiscard]] bool is_legal(const Move& move) const;
    [[nodiscard]] Move parse_uci(std::string_view text) const;
    [[nodiscard]] Position play(const Move& move) const;
    [[nodiscard]] Position play_uci(std::string_view text) const;

    [[nodiscard]] std::string san(const Move& move) const;
    [[nodiscard]] Move parse_san(std::string_view text) const;
    [[nodiscard]] Position play_san(std::string_view text) const;

    [[nodiscard]] bool is_checkmate() const;
    [[nodiscard]] bool is_stalemate() const;
    [[nodiscard]] bool is_insufficient_material() const noexcept;
    [[nodiscard]] std::uint64_t perft(unsigned depth) const;

  private:
    struct EmptyTag {};

    static constexpr std::uint8_t white_king_side = 1U << 0U;
    static constexpr std::uint8_t white_queen_side = 1U << 1U;
    static constexpr std::uint8_t black_king_side = 1U << 2U;
    static constexpr std::uint8_t black_queen_side = 1U << 3U;

    explicit Position(EmptyTag);

    std::array<char, 64> squares_{};
    Colour side_to_move_ = Colour::white;
    std::uint8_t castling_ = 0;
    int en_passant_ = -1;
    std::uint64_t halfmove_clock_ = 0;
    std::uint64_t fullmove_number_ = 1;

    [[nodiscard]] std::vector<Move> pseudo_legal_moves() const;
    [[nodiscard]] Position apply_unchecked(const Move& move) const;
    [[nodiscard]] bool is_square_attacked(int square, Colour by_colour) const;
    [[nodiscard]] int king_square(Colour colour) const;
    [[nodiscard]] bool is_capture(const Move& move) const;
};

} // namespace rook
