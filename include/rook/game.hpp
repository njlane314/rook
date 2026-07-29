#pragma once

#include "rook/position.hpp"

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace rook {

enum class PgnCommentStyle {
    brace,
    line,
};

struct PgnComment final {
    std::string text;
    PgnCommentStyle style = PgnCommentStyle::brace;

    friend bool operator==(const PgnComment&, const PgnComment&) = default;
};

struct PgnTag final {
    std::string name;
    std::string value;

    friend bool operator==(const PgnTag&, const PgnTag&) = default;
};

class Variation {
  public:
    struct Ply final {
        Move move;
        std::string san;
        std::vector<unsigned> nags;
        std::vector<PgnComment> comments;
        std::vector<Variation> variations;
    };

    Variation();
    explicit Variation(Position starting_position);

    void play(const Move& move);
    void play_uci(std::string_view move);
    void play_san(std::string_view move);

    void add_nag(unsigned nag);
    void add_comment(PgnComment comment);
    void add_variation(Variation variation);

    [[nodiscard]] const Position& starting_position() const noexcept;
    [[nodiscard]] const Position& current_position() const noexcept;
    [[nodiscard]] const std::vector<Position>& position_history() const noexcept;
    [[nodiscard]] const std::vector<Ply>& plies() const noexcept;
    [[nodiscard]] const std::vector<PgnComment>&
    leading_comments() const noexcept;
    [[nodiscard]] bool empty() const noexcept;
    [[nodiscard]] std::size_t size() const noexcept;

  private:
    std::vector<Position> positions_;
    std::vector<Ply> plies_;
    std::vector<PgnComment> leading_comments_;
};

enum class GameResult {
    ongoing,
    white_win,
    black_win,
    draw,
};

enum class Termination {
    none,
    checkmate,
    stalemate,
    insufficient_material,
    threefold_repetition,
    fivefold_repetition,
    fifty_move_rule,
    seventy_five_move_rule,
    declared,
};

struct GameOutcome final {
    GameResult result = GameResult::ongoing;
    Termination termination = Termination::none;

    friend bool operator==(const GameOutcome&, const GameOutcome&) = default;
};

class PgnError final : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

class Game {
  public:
    Game();
    explicit Game(Position starting_position);

    void play(const Move& move);
    void play_uci(std::string_view move);
    void play_san(std::string_view move);

    void add_nag(unsigned nag);
    void add_comment(PgnComment comment);
    void add_variation(Variation variation);
    void add_trailing_comment(PgnComment comment);

    [[nodiscard]] const Position& starting_position() const noexcept;
    [[nodiscard]] const Position& current_position() const noexcept;
    [[nodiscard]] const std::vector<Position>& position_history() const noexcept;
    [[nodiscard]] const Variation& main_line() const noexcept;

    [[nodiscard]] std::size_t current_repetition_count() const;
    [[nodiscard]] bool can_claim_threefold_repetition() const;
    [[nodiscard]] bool is_fivefold_repetition() const;
    [[nodiscard]] bool can_claim_fifty_move_draw() const noexcept;
    [[nodiscard]] bool is_seventy_five_move_draw() const noexcept;

    [[nodiscard]] GameOutcome outcome() const;
    [[nodiscard]] bool is_finished() const;
    void claim_draw(Termination rule);
    void declare_result(GameResult result);

    [[nodiscard]] const std::vector<PgnTag>& tags() const noexcept;
    [[nodiscard]] std::optional<std::string_view>
    tag(std::string_view name) const noexcept;
    void set_tag(std::string name, std::string value);
    bool remove_tag(std::string_view name);

    [[nodiscard]] const std::vector<PgnComment>&
    trailing_comments() const noexcept;

    [[nodiscard]] std::string pgn() const;
    [[nodiscard]] static Game from_pgn(std::string_view text);

  private:
    Variation main_line_;
    std::vector<PgnTag> tags_;
    std::vector<PgnComment> trailing_comments_;
    std::optional<GameOutcome> declared_outcome_;

    [[nodiscard]] GameOutcome automatic_outcome() const;
};

[[nodiscard]] std::string repetition_key(const Position& position);
[[nodiscard]] std::string_view pgn_result(GameResult result) noexcept;

} // namespace rook
