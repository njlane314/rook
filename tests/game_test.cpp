#include "rook/game.hpp"

#include <algorithm>
#include <exception>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

int failures = 0;

void fail(const std::string_view expression, const int line,
          const std::string_view detail = {}) {
    std::cerr << "game_test:" << line << ": check failed: " << expression;
    if (!detail.empty()) {
        std::cerr << " (" << detail << ')';
    }
    std::cerr << '\n';
    ++failures;
}

template <typename Function>
void check_throws(Function&& function, const std::string_view expression,
                  const int line) {
    try {
        std::forward<Function>(function)();
    } catch (const std::exception&) {
        return;
    } catch (...) {
        fail(expression, line, "threw a non-standard exception");
        return;
    }
    fail(expression, line, "did not throw");
}

template <typename Function>
void check_pgn_error(Function&& function, const std::string_view fragment,
                     const std::string_view expression, const int line) {
    try {
        std::forward<Function>(function)();
    } catch (const rook::PgnError& error) {
        if (std::string_view(error.what()).find(fragment) ==
            std::string_view::npos) {
            fail(expression, line,
                 "message '" + std::string(error.what()) +
                     "' does not contain '" + std::string(fragment) + "'");
        }
        return;
    } catch (const std::exception& error) {
        fail(expression, line,
             "threw the wrong exception: " + std::string(error.what()));
        return;
    } catch (...) {
        fail(expression, line, "threw a non-standard exception");
        return;
    }
    fail(expression, line, "did not throw");
}

#define CHECK(expression)                                                        \
    do {                                                                         \
        if (!(expression)) {                                                     \
            fail(#expression, __LINE__);                                         \
        }                                                                        \
    } while (false)

#define CHECK_THROWS(expression)                                                 \
    check_throws([&] { static_cast<void>(expression); }, #expression, __LINE__)

#define CHECK_PGN_ERROR(expression, fragment)                                    \
    check_pgn_error([&] { static_cast<void>(expression); }, fragment,            \
                    #expression, __LINE__)

using rook::Game;
using rook::GameOutcome;
using rook::GameResult;
using rook::PgnComment;
using rook::PgnCommentStyle;
using rook::Position;
using rook::Termination;
using rook::Variation;

void compare_variations(const Variation& left, const Variation& right) {
    CHECK(left.starting_position().fen() == right.starting_position().fen());
    CHECK(left.current_position().fen() == right.current_position().fen());
    CHECK(left.position_history().size() == right.position_history().size());
    CHECK(left.leading_comments() == right.leading_comments());
    CHECK(left.size() == right.size());
    if (left.size() != right.size()) {
        return;
    }
    for (std::size_t index = 0; index < left.size(); ++index) {
        const auto& left_ply = left.plies()[index];
        const auto& right_ply = right.plies()[index];
        CHECK(left_ply.move == right_ply.move);
        CHECK(left_ply.san == right_ply.san);
        CHECK(left_ply.nags == right_ply.nags);
        CHECK(left_ply.comments == right_ply.comments);
        CHECK(left_ply.variations.size() == right_ply.variations.size());
        const auto branch_count =
            std::min(left_ply.variations.size(), right_ply.variations.size());
        for (std::size_t branch = 0; branch < branch_count; ++branch) {
            compare_variations(left_ply.variations[branch],
                               right_ply.variations[branch]);
        }
    }
}

void test_variation_history_and_annotations() {
    Variation line;
    CHECK(line.empty());
    CHECK(line.position_history().size() == 1U);
    CHECK(line.current_position().fen() == Position::initial().fen());

    line.add_comment(PgnComment{"Opening note", PgnCommentStyle::brace});
    line.play_san("e4");
    line.add_nag(1);
    line.add_comment(
        PgnComment{" claims central space", PgnCommentStyle::line});
    line.play_uci("e7e5");

    CHECK(!line.empty());
    CHECK(line.size() == 2U);
    CHECK(line.position_history().size() == 3U);
    CHECK(line.starting_position().fen() == Position::initial().fen());
    CHECK(line.plies()[0].san == "e4");
    CHECK(line.plies()[0].move.uci() == "e2e4");
    CHECK(line.plies()[0].nags == std::vector<unsigned>{1});
    CHECK(line.plies()[0].comments.size() == 1U);
    CHECK(line.leading_comments().size() == 1U);
    CHECK(line.current_position().side_to_move() == rook::Colour::white);

    Variation alternative(Position::initial());
    alternative.play_san("d4");
    alternative.add_comment(
        PgnComment{"Queen pawn", PgnCommentStyle::brace});

    Variation main;
    main.play_san("e4");
    main.add_variation(alternative);
    CHECK(main.plies()[0].variations.size() == 1U);
    CHECK(main.plies()[0].variations[0].plies()[0].san == "d4");

    Variation wrong_start(main.current_position());
    wrong_start.play_san("e5");
    CHECK_THROWS(main.add_variation(wrong_start));
    CHECK_THROWS(Variation{}.add_nag(1));
    CHECK_THROWS(Variation{}.add_variation(Variation{}));
    CHECK_THROWS(line.add_nag(256));
    CHECK_THROWS(line.add_comment(
        PgnComment{"bad } brace", PgnCommentStyle::brace}));
    CHECK_THROWS(line.add_comment(
        PgnComment{"two\nlines", PgnCommentStyle::line}));
    CHECK_THROWS(line.play_san("e5"));
}

void test_repetition_keys() {
    const Position initial = Position::initial();
    const Position changed_clocks = Position::from_fen(
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 87 42");
    CHECK(rook::repetition_key(initial) ==
          rook::repetition_key(changed_clocks));

    const Position different_side = Position::from_fen(
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR b KQkq - 0 1");
    const Position different_rights = Position::from_fen(
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w Qkq - 0 1");
    CHECK(rook::repetition_key(initial) !=
          rook::repetition_key(different_side));
    CHECK(rook::repetition_key(initial) !=
          rook::repetition_key(different_rights));

    const Position after_e4 = initial.play_uci("e2e4");
    const Position after_e4_without_target = Position::from_fen(
        "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 91 20");
    CHECK(after_e4.en_passant_square() == "e3");
    CHECK(rook::repetition_key(after_e4) ==
          rook::repetition_key(after_e4_without_target));

    const Position before_capture = Position::from_fen(
        "4k3/3p4/8/4P3/8/8/8/4K3 b - - 0 1");
    const Position legal_target = before_capture.play_uci("d7d5");
    const Position no_legal_target = Position::from_fen(
        "4k3/8/8/3pP3/8/8/8/4K3 w - - 0 2");
    CHECK(rook::repetition_key(legal_target) !=
          rook::repetition_key(no_legal_target));

    const Position pinned_target = Position::from_fen(
        "k7/8/8/4KPpr/8/8/8/8 w - g6 0 2");
    const Position pinned_without_target = Position::from_fen(
        "k7/8/8/4KPpr/8/8/8/8 w - - 73 19");
    CHECK(rook::repetition_key(pinned_target) ==
          rook::repetition_key(pinned_without_target));
}

void play_knight_cycle(Game& game) {
    game.play_uci("g1f3");
    game.play_uci("g8f6");
    game.play_uci("f3g1");
    game.play_uci("f6g8");
}

void test_repetition_draws() {
    Game game;
    CHECK(game.current_repetition_count() == 1U);
    play_knight_cycle(game);
    CHECK(game.current_repetition_count() == 2U);
    CHECK(!game.can_claim_threefold_repetition());
    play_knight_cycle(game);
    CHECK(game.current_repetition_count() == 3U);
    CHECK(game.can_claim_threefold_repetition());
    CHECK(!game.is_finished());

    Game claimed = game;
    claimed.claim_draw(Termination::threefold_repetition);
    CHECK(claimed.outcome() ==
          (GameOutcome{GameResult::draw,
                       Termination::threefold_repetition}));
    CHECK(claimed.is_finished());
    CHECK_THROWS(claimed.play_uci("g1f3"));

    CHECK_THROWS(game.claim_draw(Termination::fifty_move_rule));
    play_knight_cycle(game);
    CHECK(game.current_repetition_count() == 4U);
    CHECK(!game.is_fivefold_repetition());
    play_knight_cycle(game);
    CHECK(game.current_repetition_count() == 5U);
    CHECK(game.is_fivefold_repetition());
    CHECK(game.outcome() ==
          (GameOutcome{GameResult::draw,
                       Termination::fivefold_repetition}));
    CHECK_THROWS(game.play_uci("g1f3"));
}

void test_move_count_draws_and_terminal_results() {
    Game fifty(Position::from_fen(
        "4k3/8/8/8/8/8/8/R3K3 w - - 99 50"));
    CHECK(!fifty.can_claim_fifty_move_draw());
    fifty.play_uci("a1a2");
    CHECK(fifty.current_position().halfmove_clock() == 100U);
    CHECK(fifty.can_claim_fifty_move_draw());
    CHECK(!fifty.is_finished());
    fifty.claim_draw(Termination::fifty_move_rule);
    CHECK(fifty.outcome() ==
          (GameOutcome{GameResult::draw, Termination::fifty_move_rule}));

    Game seventy_five(Position::from_fen(
        "4k3/8/8/8/8/8/8/R3K3 w - - 149 75"));
    seventy_five.play_uci("a1a2");
    CHECK(seventy_five.is_seventy_five_move_draw());
    CHECK(seventy_five.outcome() ==
          (GameOutcome{GameResult::draw,
                       Termination::seventy_five_move_rule}));

    Game mate(Position::from_fen(
        "7k/5Q2/6K1/8/8/8/8/8 w - - 149 42"));
    mate.play_san("Qg7#");
    CHECK(mate.current_position().halfmove_clock() == 150U);
    CHECK(mate.outcome() ==
          (GameOutcome{GameResult::white_win, Termination::checkmate}));

    const Game stalemate(Position::from_fen(
        "7k/5Q2/6K1/8/8/8/8/8 b - - 0 1"));
    CHECK(stalemate.outcome() ==
          (GameOutcome{GameResult::draw, Termination::stalemate}));

    const Game insufficient(Position::from_fen(
        "7k/8/8/8/8/8/8/K7 w - - 0 1"));
    CHECK(insufficient.outcome() ==
          (GameOutcome{GameResult::draw,
                       Termination::insufficient_material}));
}

void test_declared_results_and_tags() {
    Game game;
    game.set_tag("Event", "Training \"match\" \\ board");
    game.set_tag("Site", "Local");
    game.set_tag("Site", "London");
    CHECK(game.tags().size() == 2U);
    CHECK(game.tag("Event") == "Training \"match\" \\ board");
    CHECK(game.tag("Site") == "London");
    CHECK(!game.tag("Missing").has_value());
    CHECK(game.remove_tag("Site"));
    CHECK(!game.remove_tag("Site"));

    game.play_san("e4");
    game.declare_result(GameResult::black_win);
    CHECK(game.outcome() ==
          (GameOutcome{GameResult::black_win, Termination::declared}));
    CHECK(game.is_finished());
    CHECK_THROWS(game.play_san("e5"));

    const std::string exported = game.pgn();
    CHECK(exported.find("[Event \"Training \\\"match\\\" \\\\ board\"]") !=
          std::string::npos);
    CHECK(exported.find("[Result \"0-1\"]") != std::string::npos);
    CHECK(exported.find("1. e4 0-1") != std::string::npos);

    const Game imported = Game::from_pgn(exported);
    CHECK(imported.outcome() ==
          (GameOutcome{GameResult::black_win, Termination::declared}));
    CHECK(imported.tag("Event") == "Training \"match\" \\ board");

    game.declare_result(GameResult::ongoing);
    CHECK(!game.is_finished());
    game.play_san("e5");

    CHECK_THROWS(game.set_tag("", "value"));
    CHECK_THROWS(game.set_tag("1Bad", "value"));
    CHECK_THROWS(game.set_tag("Bad-Name", "value"));
    CHECK_THROWS(game.set_tag("Name", "bad\nvalue"));
    const std::string nul_value{"bad\0value", 9};
    CHECK_THROWS(game.set_tag("Name", nul_value));

    Game initial;
    initial.set_tag("SetUp", "1");
    initial.set_tag("FEN", "7k/8/8/8/8/8/8/K7 w - - 0 1");
    const std::string cleaned = initial.pgn();
    CHECK(cleaned.find("[SetUp ") == std::string::npos);
    CHECK(cleaned.find("[FEN ") == std::string::npos);
}

void test_pgn_study_round_trip() {
    constexpr std::string_view source =
        R"([Event "Teaching \"game\""]
[Site "Local\\Lab"]
[Annotator "A. Coach"]
[Result "*"]

{Main line} 1. e4 {King pawn} e5 $1 2. Nf3!? Nc6
3. Bb5 a6 (3... Nf6 {Berlin} 4. O-O (4. d3 $5 {Quiet}))
4. Ba4 Nf6 * ;source tail
)";

    const Game game = Game::from_pgn(source);
    CHECK(game.tag("Event") == "Teaching \"game\"");
    CHECK(game.tag("Site") == "Local\\Lab");
    CHECK(game.tag("Annotator") == "A. Coach");
    CHECK(game.outcome() == GameOutcome{});
    CHECK(game.main_line().size() == 8U);
    CHECK((game.main_line().leading_comments() ==
          std::vector<PgnComment>{
              PgnComment{"Main line", PgnCommentStyle::brace}}));
    CHECK((game.main_line().plies()[0].comments ==
          std::vector<PgnComment>{
              PgnComment{"King pawn", PgnCommentStyle::brace}}));
    CHECK(game.main_line().plies()[1].nags ==
          std::vector<unsigned>{1});
    CHECK(game.main_line().plies()[2].nags ==
          std::vector<unsigned>{5});

    const auto& a6 = game.main_line().plies()[5];
    CHECK(a6.variations.size() == 1U);
    const auto& berlin = a6.variations[0];
    CHECK(berlin.size() == 2U);
    CHECK(berlin.plies()[0].san == "Nf6");
    CHECK((berlin.plies()[0].comments ==
          std::vector<PgnComment>{
              PgnComment{"Berlin", PgnCommentStyle::brace}}));
    CHECK(berlin.plies()[1].variations.size() == 1U);
    const auto& quiet = berlin.plies()[1].variations[0];
    CHECK(quiet.size() == 1U);
    CHECK(quiet.plies()[0].san == "d3");
    CHECK(quiet.plies()[0].nags == std::vector<unsigned>{5});
    CHECK((game.trailing_comments() ==
          std::vector<PgnComment>{
              PgnComment{"source tail", PgnCommentStyle::line}}));

    const std::string exported = game.pgn();
    CHECK(exported.find("(3... Nf6") != std::string::npos);
    CHECK(exported.find("(4. d3 $5 {Quiet})") != std::string::npos);
    CHECK(exported.find(";source tail") != std::string::npos);

    const Game round_trip = Game::from_pgn(exported);
    CHECK(round_trip.tags() == game.tags());
    CHECK(round_trip.trailing_comments() == game.trailing_comments());
    compare_variations(round_trip.main_line(), game.main_line());
}

void test_custom_start_pgn() {
    constexpr std::string_view source =
        R"([Event "Mate study"]
[SetUp "1"]
[FEN "7k/5Q2/6K1/8/8/8/8/8 w - - 149 42"]
[Result "1-0"]

42. Qg7# 1-0
)";
    const Game game = Game::from_pgn(source);
    CHECK(game.starting_position().fullmove_number() == 42U);
    CHECK(game.outcome() ==
          (GameOutcome{GameResult::white_win, Termination::checkmate}));

    const std::string exported = game.pgn();
    CHECK(exported.find("[SetUp \"1\"]") != std::string::npos);
    CHECK(exported.find(
              "[FEN \"7k/5Q2/6K1/8/8/8/8/8 w - - 149 42\"]") !=
          std::string::npos);
    CHECK(exported.find("42. Qg7# 1-0") != std::string::npos);
    const Game round_trip = Game::from_pgn(exported);
    compare_variations(round_trip.main_line(), game.main_line());
    CHECK(round_trip.outcome() == game.outcome());

    Game generated(Position::from_fen(
        "4k3/8/8/8/8/8/8/R3K3 b - - 0 42"));
    generated.play_san("Ke7");
    const std::string generated_pgn = generated.pgn();
    CHECK(generated_pgn.find("[SetUp \"1\"]") != std::string::npos);
    CHECK(generated_pgn.find(
              "[FEN \"4k3/8/8/8/8/8/8/R3K3 b - - 0 42\"]") !=
          std::string::npos);
    CHECK(generated_pgn.find("42... Ke7 *") != std::string::npos);
    const Game generated_round_trip = Game::from_pgn(generated_pgn);
    compare_variations(generated_round_trip.main_line(),
                       generated.main_line());
}

void test_claimed_draw_pgn_round_trip() {
    Game repeated;
    play_knight_cycle(repeated);
    play_knight_cycle(repeated);
    repeated.claim_draw(Termination::threefold_repetition);
    const Game repeated_import = Game::from_pgn(repeated.pgn());
    CHECK(repeated_import.outcome() ==
          (GameOutcome{GameResult::draw,
                       Termination::threefold_repetition}));

    Game fifty(Position::from_fen(
        "4k3/8/8/8/8/8/8/R3K3 w - - 99 50"));
    fifty.play_uci("a1a2");
    fifty.claim_draw(Termination::fifty_move_rule);
    const Game fifty_import = Game::from_pgn(fifty.pgn());
    CHECK(fifty_import.outcome() ==
          (GameOutcome{GameResult::draw, Termination::fifty_move_rule}));
}

void test_empty_and_line_comment_pgn() {
    const Game empty = Game::from_pgn("[Result \"*\"]\n\n*\n");
    CHECK(empty.main_line().empty());
    CHECK(!empty.is_finished());

    const Game comments = Game::from_pgn(
        "[Result \"*\"]\n\n1. e4 ; a line comment\n e5 *\n");
    CHECK((comments.main_line().plies()[0].comments ==
          std::vector<PgnComment>{
              PgnComment{" a line comment", PgnCommentStyle::line}}));
    const Game round_trip = Game::from_pgn(comments.pgn());
    CHECK(round_trip.main_line().plies()[0].comments ==
          comments.main_line().plies()[0].comments);
}

void test_rav_repetition_history() {
    constexpr std::string_view terminal_branch = R"([Result "*"]

1. Nf3 Nf6 2. Ng1 Ng8 3. Nf3 Nf6 4. Ng1 Ng8
5. Nf3 (5. Nh3 Nh6 6. Ng1 Ng8 7. Nf3
    (7. Nh3 Nh6 8. Ng1 Ng8)) *
)";
    const Game game = Game::from_pgn(terminal_branch);
    const auto& outer = game.main_line().plies()[8].variations[0];
    const auto& inner = outer.plies()[4].variations[0];
    CHECK(inner.size() == 4U);
    CHECK(rook::repetition_key(inner.current_position()) ==
          rook::repetition_key(Position::initial()));

    constexpr std::string_view continued_branch = R"([Result "*"]

1. Nf3 Nf6 2. Ng1 Ng8 3. Nf3 Nf6 4. Ng1 Ng8
5. Nf3 (5. Nh3 Nh6 6. Ng1 Ng8 7. Nf3
    (7. Nh3 Nh6 8. Ng1 Ng8 9. Nf3)) *
)";
    CHECK_PGN_ERROR(Game::from_pgn(continued_branch),
                    "automatic terminal position");
}

void test_malformed_pgn() {
    CHECK_PGN_ERROR(Game::from_pgn(""), "no result marker");
    CHECK_PGN_ERROR(Game::from_pgn("1. e4"), "no result marker");
    CHECK_PGN_ERROR(
        Game::from_pgn("[Event \"unfinished]\n\n*\n"),
        "line break in PGN tag value");
    CHECK_PGN_ERROR(
        Game::from_pgn(
            "[Event \"one\"]\n[Event \"two\"]\n[Result \"*\"]\n\n*\n"),
        "duplicate PGN tag");
    CHECK_PGN_ERROR(Game::from_pgn("[1Event \"bad\"]\n\n*\n"),
                    "invalid or empty tag name");
    CHECK_PGN_ERROR(
        Game::from_pgn("[Result \"1-0\"]\n\n1. e4 *\n"),
        "Result tag contradicts");
    CHECK_PGN_ERROR(
        Game::from_pgn("[SetUp \"1\"]\n[Result \"*\"]\n\n*\n"),
        "requires a FEN tag");
    CHECK_PGN_ERROR(
        Game::from_pgn(
            "[FEN \"7k/8/8/8/8/8/8/K7 w - - 0 1\"]\n"
            "[Result \"*\"]\n\n*\n"),
        "requires SetUp");
    CHECK_PGN_ERROR(
        Game::from_pgn(
            "[SetUp \"1\"]\n[FEN \"not a FEN\"]\n[Result \"*\"]\n\n*\n"),
        "invalid PGN FEN");
    CHECK_PGN_ERROR(Game::from_pgn("1. e5 *\n"), "illegal SAN");
    CHECK_PGN_ERROR(Game::from_pgn("1. e4\x1b[2J *\n"), "control byte");
    std::string raw_c1 = "1. e4 ";
    raw_c1.push_back(static_cast<char>(0x9b));
    raw_c1 += " *\n";
    CHECK_PGN_ERROR(Game::from_pgn(raw_c1), "control byte");
    CHECK_PGN_ERROR(Game::from_pgn("1. e4 \xc2\x9b *\n"), "control byte");
    CHECK_PGN_ERROR(Game::from_pgn("2. e4 *\n"),
                    "move number does not match");
    CHECK_PGN_ERROR(Game::from_pgn("(1. e4) *\n"),
                    "no preceding move");
    CHECK_PGN_ERROR(Game::from_pgn("1. e4 () *\n"),
                    "variation contains no move");
    CHECK_PGN_ERROR(Game::from_pgn("1. e4 (1. d4\n"),
                    "unterminated variation");
    CHECK_PGN_ERROR(Game::from_pgn("1. e4) *\n"), "unmatched");
    CHECK_PGN_ERROR(Game::from_pgn("1. e4 {unfinished *\n"),
                    "unterminated brace comment");
    CHECK_PGN_ERROR(Game::from_pgn("$1 *\n"), "no preceding move");
    CHECK_PGN_ERROR(Game::from_pgn("1. e4 $256 *\n"), "$0 through $255");
    CHECK_PGN_ERROR(Game::from_pgn("1. e4!!! *\n"),
                    "malformed symbolic annotation");
    CHECK_PGN_ERROR(Game::from_pgn("1. e4 (1. d4 *) *\n"),
                    "result marker is not allowed");
    CHECK_PGN_ERROR(Game::from_pgn("1. e4 * e5\n"),
                    "only comments may follow");

    std::string deeply_nested = "1. e4 ";
    for (unsigned depth = 0; depth < 65; ++depth) {
        deeply_nested += "(1. d4 ";
    }
    deeply_nested.append(65, ')');
    deeply_nested += " *\n";
    CHECK_PGN_ERROR(Game::from_pgn(deeply_nested),
                    "variation nesting exceeds 64 levels");

    CHECK_PGN_ERROR(
        Game::from_pgn(
            "[SetUp \"1\"]\n"
            "[FEN \"7k/5Q2/6K1/8/8/8/8/8 w - - 0 42\"]\n"
            "[Result \"1-0\"]\n\n42. Qg7# Kh7 1-0\n"),
        "automatic terminal position");
    CHECK_PGN_ERROR(
        Game::from_pgn(
            "[SetUp \"1\"]\n"
            "[FEN \"4k3/8/8/8/8/8/8/R3K3 w - - 149 75\"]\n"
            "[Result \"1/2-1/2\"]\n\n75. Ra2 Ke7 1/2-1/2\n"),
        "automatic terminal position");
    CHECK_PGN_ERROR(
        Game::from_pgn(
            "[Result \"1/2-1/2\"]\n\n"
            "1. Nf3 Nf6 2. Ng1 Ng8 3. Nf3 Nf6 4. Ng1 Ng8 "
            "5. Nf3 Nf6 6. Ng1 Ng8 7. Nf3 Nf6 8. Ng1 Ng8 "
            "9. Nf3 1/2-1/2\n"),
        "automatic terminal position");

    CHECK_PGN_ERROR(
        Game::from_pgn(std::string(8U * 1024U * 1024U + 1U, ' ')),
        "exceeds 8 MiB limit");

    const std::string terminal_star =
        "[SetUp \"1\"]\n"
        "[FEN \"7k/6Q1/6K1/8/8/8/8/8 b - - 0 1\"]\n"
        "[Result \"*\"]\n\n*\n";
    CHECK_PGN_ERROR(Game::from_pgn(terminal_star),
                    "terminal position");
}

template <typename Function>
void run_test(const std::string_view name, Function&& function) {
    try {
        std::forward<Function>(function)();
    } catch (const std::exception& error) {
        fail(name, 0, error.what());
    } catch (...) {
        fail(name, 0, "unexpected non-standard exception");
    }
}

} // namespace

int main() {
    run_test("variation history and annotations",
             test_variation_history_and_annotations);
    run_test("repetition keys", test_repetition_keys);
    run_test("repetition draws", test_repetition_draws);
    run_test("move-count draws and terminal results",
             test_move_count_draws_and_terminal_results);
    run_test("declared results and tags", test_declared_results_and_tags);
    run_test("PGN study round trip", test_pgn_study_round_trip);
    run_test("custom-start PGN", test_custom_start_pgn);
    run_test("claimed-draw PGN round trip",
             test_claimed_draw_pgn_round_trip);
    run_test("empty and line-comment PGN",
             test_empty_and_line_comment_pgn);
    run_test("RAV repetition history", test_rav_repetition_history);
    run_test("malformed PGN", test_malformed_pgn);

    if (failures != 0) {
        std::cerr << "game_test: " << failures << " failure";
        if (failures != 1) {
            std::cerr << 's';
        }
        std::cerr << '\n';
        return 1;
    }
    std::cout << "game_test: all checks passed\n";
    return 0;
}
