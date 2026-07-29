#include "rook/position.hpp"

#include <algorithm>
#include <cstdint>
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
    std::cerr << "position_test:" << line << ": check failed: " << expression;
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

#define CHECK(expression)                                                        \
    do {                                                                         \
        if (!(expression)) {                                                     \
            fail(#expression, __LINE__);                                         \
        }                                                                        \
    } while (false)

#define CHECK_THROWS(expression)                                                 \
    check_throws([&] { static_cast<void>(expression); }, #expression, __LINE__)

using rook::Colour;
using rook::Move;
using rook::PieceType;
using rook::Position;

bool has_move(const Position& position, const std::string_view uci) {
    const Move wanted = Move::from_uci(uci);
    const std::vector<Move> moves = position.legal_moves();
    return std::find(moves.begin(), moves.end(), wanted) != moves.end();
}

void check_perft(const Position& position, const unsigned depth,
                 const std::uint64_t expected, const int line) {
    const std::uint64_t actual = position.perft(depth);
    if (actual != expected) {
        fail("perft reference count", line,
             "depth " + std::to_string(depth) + ": expected " +
                 std::to_string(expected) + ", got " +
                 std::to_string(actual));
    }
}

#define CHECK_PERFT(position, depth, expected)                                   \
    check_perft(position, depth, expected, __LINE__)

void test_move_notation() {
    const Move long_diagonal = Move::from_uci("a1h8");
    CHECK(long_diagonal.from() == 0);
    CHECK(long_diagonal.to() == 63);
    CHECK(long_diagonal.promotion() == PieceType::none);
    CHECK(long_diagonal.uci() == "a1h8");

    const Move promotion = Move::from_uci("e7e8n");
    CHECK(promotion.from() == 52);
    CHECK(promotion.to() == 60);
    CHECK(promotion.promotion() == PieceType::knight);
    CHECK(promotion.uci() == "e7e8n");
    CHECK(promotion == Move(52, 60, PieceType::knight));
    CHECK(!(promotion == Move(52, 60, PieceType::queen)));

    CHECK(Move(12, 28).uci() == "e2e4");
    CHECK(Move::from_uci("a7a8q").promotion() == PieceType::queen);
    CHECK(Move::from_uci("a7a8r").promotion() == PieceType::rook);
    CHECK(Move::from_uci("a7a8b").promotion() == PieceType::bishop);
    CHECK(Move::from_uci("a7a8n").promotion() == PieceType::knight);

    constexpr std::string_view invalid_moves[] = {
        "",       "e2",    "e2e",   "e2e4qq", "i2e4", "e0e4",
        "e2i4",   "e2e9",  "E2e4",  "e2E4",   "a7a8k", "a7a8p",
        "a7a8Q",  "e2-e4", " e2e4", "e2e4 ",
    };
    for (const std::string_view text : invalid_moves) {
        CHECK_THROWS(Move::from_uci(text));
    }

    CHECK_THROWS(Move(-1, 0));
    CHECK_THROWS(Move(0, 64));
    CHECK_THROWS(Move(8, 16, PieceType::pawn));
    CHECK_THROWS(Move(8, 16, PieceType::king));
}

void test_initial_position_and_coordinates() {
    constexpr std::string_view initial_fen =
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

    const Position position = Position::initial();
    CHECK(position.fen() == initial_fen);
    CHECK(Position{}.fen() == initial_fen);
    CHECK(position.side_to_move() == Colour::white);
    CHECK(position.castling_rights() == "KQkq");
    CHECK(!position.en_passant_square().has_value());
    CHECK(position.halfmove_clock() == 0U);
    CHECK(position.fullmove_number() == 1U);

    CHECK(position.piece_at(0, 1) == 'R');
    CHECK(position.piece_at(1, 1) == 'N');
    CHECK(position.piece_at(2, 1) == 'B');
    CHECK(position.piece_at(3, 1) == 'Q');
    CHECK(position.piece_at(4, 1) == 'K');
    CHECK(position.piece_at(0, 2) == 'P');
    CHECK(position.piece_at("a8") == 'r');
    CHECK(position.piece_at("b8") == 'n');
    CHECK(position.piece_at("c8") == 'b');
    CHECK(position.piece_at("d8") == 'q');
    CHECK(position.piece_at("e8") == 'k');
    CHECK(position.piece_at("h7") == 'p');
    CHECK(position.piece_at("d4") == '.');

    CHECK_THROWS(position.piece_at(-1, 1));
    CHECK_THROWS(position.piece_at(8, 1));
    CHECK_THROWS(position.piece_at(0, 0));
    CHECK_THROWS(position.piece_at(0, 9));
    CHECK_THROWS(position.piece_at(""));
    CHECK_THROWS(position.piece_at("a"));
    CHECK_THROWS(position.piece_at("a9"));
    CHECK_THROWS(position.piece_at("A1"));
}

void test_fen_round_trip_and_validation() {
    constexpr std::string_view positions[] = {
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
        "4k3/8/8/8/8/8/8/4K3 b - - 17 42",
        "r3k2r/ppp2ppp/8/3pP3/8/8/PPP2PPP/R3K2R w KQkq d6 7 23",
        "4k3/8/8/8/8/8/8/R3K2R w KQ - 18446744073709551615 1",
    };
    for (const std::string_view fen : positions) {
        CHECK(Position::from_fen(fen).fen() == fen);
    }

    const Position ep = Position::from_fen(positions[2]);
    CHECK(ep.en_passant_square().has_value());
    CHECK(*ep.en_passant_square() == "d6");
    CHECK(ep.halfmove_clock() == 7U);
    CHECK(ep.fullmove_number() == 23U);

    constexpr std::string_view invalid_fens[] = {
        "",
        "4k3/8/8/8/8/8/8/4K3",
        "4k3/8/8/8/8/8/8/4K3 w - - 0",
        "4k3/8/8/8/8/8/8/4K3 w - - 0 1 extra",
        "4k3/8/8/8/8/8/4K3 w - - 0 1",
        "4k3/8/8/8/8/8/8/8/4K3 w - - 0 1",
        "4k3/8/8/8/8/8/8/6K w - - 0 1",
        "4k3/8/8/8/8/8/8/9 w - - 0 1",
        "4k3/8/8/8/8/8/8/40K3 w - - 0 1",
        "4k3/8/8/8/8/8/8/3XK3 w - - 0 1",
        "4k3/8/8/8/8/8/8/4K3 x - - 0 1",
        "4k3/8/8/8/8/8/8/4K3 w A - 0 1",
        "4k3/8/8/8/8/8/8/4K3 w KK - 0 1",
        "4k3/8/8/8/8/8/8/4K3 w - i6 0 1",
        "4k3/8/8/8/8/8/8/4K3 w - e4 0 1",
        "4k3/8/8/8/8/8/8/4K3 w - - -1 1",
        "4k3/8/8/8/8/8/8/4K3 w - - +1 1",
        "4k3/8/8/8/8/8/8/4K3 w - - 1x 1",
        "4k3/8/8/8/8/8/8/4K3 w - - 0 0",
        "4k3/8/8/8/8/8/8/4K3 w - - 0 -1",
        "4k3/8/8/8/8/8/8/4K3 w - - 0 1x",
        "4k3/8/8/8/8/8/8/4K3 w - - 18446744073709551616 1",
        "4k3/8/8/8/8/8/8/4K3  w - - 0 1",
        " 4k3/8/8/8/8/8/8/4K3 w - - 0 1",
        "4k3/8/8/8/8/8/8/4K3 w - - 0 1 ",
    };
    for (const std::string_view fen : invalid_fens) {
        CHECK_THROWS(Position::from_fen(fen));
    }
}

void test_basic_move_generation() {
    const Position initial = Position::initial();
    CHECK(initial.legal_moves().size() == 20U);
    CHECK(initial.is_legal(Move::from_uci("e2e4")));
    CHECK(initial.is_legal(Move::from_uci("g1f3")));
    CHECK(!initial.is_legal(Move::from_uci("e2e5")));
    CHECK(!initial.is_legal(Move::from_uci("e7e5")));
    CHECK(initial.parse_uci("e2e4") == Move::from_uci("e2e4"));
    CHECK_THROWS(initial.parse_uci("e2e5"));
    CHECK_THROWS(initial.parse_uci("e7e5"));
    CHECK_THROWS(initial.parse_uci("e2e4q"));

    const Position pawn = Position::from_fen(
        "4k3/8/8/3p4/4P3/8/8/4K3 w - - 0 1");
    CHECK(has_move(pawn, "e4e5"));
    CHECK(has_move(pawn, "e4d5"));

    const Position knight = Position::from_fen(
        "4k3/8/8/8/3N4/8/8/4K3 w - - 0 1");
    constexpr std::string_view knight_moves[] = {
        "d4b3", "d4b5", "d4c2", "d4c6",
        "d4e2", "d4e6", "d4f3", "d4f5",
    };
    for (const std::string_view move : knight_moves) {
        CHECK(has_move(knight, move));
    }

    const Position bishop = Position::from_fen(
        "4k3/8/8/8/3B4/8/8/4K3 w - - 0 1");
    CHECK(has_move(bishop, "d4a1"));
    CHECK(has_move(bishop, "d4a7"));
    CHECK(has_move(bishop, "d4g1"));
    CHECK(has_move(bishop, "d4h8"));
    CHECK(!has_move(bishop, "d4d5"));

    const Position rook = Position::from_fen(
        "4k3/8/8/8/3R4/8/8/4K3 w - - 0 1");
    CHECK(has_move(rook, "d4d1"));
    CHECK(has_move(rook, "d4d8"));
    CHECK(has_move(rook, "d4a4"));
    CHECK(has_move(rook, "d4h4"));
    CHECK(!has_move(rook, "d4e5"));

    const Position queen = Position::from_fen(
        "4k3/8/8/8/3Q4/8/8/4K3 w - - 0 1");
    CHECK(has_move(queen, "d4d8"));
    CHECK(has_move(queen, "d4h4"));
    CHECK(has_move(queen, "d4a1"));
    CHECK(has_move(queen, "d4h8"));

    const Position king = Position::from_fen(
        "4k3/8/8/8/4K3/8/8/8 w - - 0 1");
    constexpr std::string_view king_moves[] = {
        "e4d3", "e4e3", "e4f3", "e4d4",
        "e4f4", "e4d5", "e4e5", "e4f5",
    };
    for (const std::string_view move : king_moves) {
        CHECK(has_move(king, move));
    }
}

void test_immutable_transitions_and_clocks() {
    constexpr std::string_view initial_fen =
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
    const Position initial = Position::initial();
    const Position after_e4 = initial.play_uci("e2e4");

    CHECK(initial.fen() == initial_fen);
    CHECK(after_e4.fen() ==
          "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1");
    CHECK(after_e4.en_passant_square().has_value());
    CHECK(*after_e4.en_passant_square() == "e3");

    const Position after_e5 = after_e4.play_uci("e7e5");
    CHECK(after_e5.side_to_move() == Colour::white);
    CHECK(after_e5.fullmove_number() == 2U);
    CHECK(after_e5.en_passant_square().has_value());
    CHECK(*after_e5.en_passant_square() == "e6");

    const Position after_nf3 = after_e5.play_uci("g1f3");
    CHECK(!after_nf3.en_passant_square().has_value());
    CHECK(after_nf3.halfmove_clock() == 1U);
    CHECK(after_nf3.fullmove_number() == 2U);
    const Position after_nc6 = after_nf3.play_uci("b8c6");
    CHECK(after_nc6.halfmove_clock() == 2U);
    CHECK(after_nc6.fullmove_number() == 3U);

    const Position capture = Position::from_fen(
        "4k3/8/8/3p4/4P3/8/8/4K3 w - - 9 17");
    const Position after_capture = capture.play_uci("e4d5");
    CHECK(after_capture.halfmove_clock() == 0U);
    CHECK(after_capture.fullmove_number() == 17U);
    CHECK(after_capture.piece_at("d5") == 'P');
    CHECK(after_capture.piece_at("e4") == '.');

    CHECK_THROWS(initial.play_uci("e2e5"));
    CHECK_THROWS(initial.play(Move::from_uci("e7e5")));
}

void test_check_pins_and_double_check() {
    const Position checked = Position::from_fen(
        "k3r3/8/8/8/8/8/8/4K3 w - - 0 1");
    CHECK(checked.in_check());
    CHECK(checked.in_check(Colour::white));
    CHECK(!checked.in_check(Colour::black));

    const Position pinned = Position::from_fen(
        "k3r3/8/8/8/8/8/4R3/4K3 w - - 0 1");
    CHECK(!pinned.in_check());
    CHECK(!pinned.is_legal(Move::from_uci("e2d2")));
    CHECK(pinned.is_legal(Move::from_uci("e2e3")));
    CHECK(pinned.is_legal(Move::from_uci("e2e8")));

    const Position double_check = Position::from_fen(
        "k3r3/8/8/8/1b6/8/7R/4K3 w - - 0 1");
    CHECK(double_check.in_check());
    CHECK(!double_check.legal_moves().empty());
    for (const Move& move : double_check.legal_moves()) {
        CHECK(move.from() == 4);
    }
}

void test_castling() {
    const Position open = Position::from_fen(
        "r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1");
    CHECK(has_move(open, "e1g1"));
    CHECK(has_move(open, "e1c1"));

    const Position castled = open.play_uci("e1g1");
    CHECK(castled.fen() ==
          "r3k2r/8/8/8/8/8/8/R4RK1 b kq - 1 1");
    CHECK(open.piece_at("e1") == 'K');
    CHECK(open.piece_at("h1") == 'R');

    const Position through_check = Position::from_fen(
        "r3k2r/8/8/8/8/5r2/8/R3K2R w KQkq - 0 1");
    CHECK(!has_move(through_check, "e1g1"));
    CHECK(has_move(through_check, "e1c1"));

    const Position out_of_check = Position::from_fen(
        "r3k2r/8/8/8/8/4r3/8/R3K2R w KQkq - 0 1");
    CHECK(out_of_check.in_check());
    CHECK(!has_move(out_of_check, "e1g1"));
    CHECK(!has_move(out_of_check, "e1c1"));

    const Position no_rights = Position::from_fen(
        "r3k2r/8/8/8/8/8/8/R3K2R w - - 0 1");
    CHECK(!has_move(no_rights, "e1g1"));
    CHECK(!has_move(no_rights, "e1c1"));

    const Position rook_moved = open.play_uci("h1h2");
    CHECK(rook_moved.castling_rights() == "Qkq");
    CHECK(rook_moved.halfmove_clock() == 1U);
    const Position black_rook_moved = rook_moved.play_uci("h8h7");
    CHECK(black_rook_moved.castling_rights() == "Qq");
    CHECK(black_rook_moved.halfmove_clock() == 2U);
    CHECK(black_rook_moved.fullmove_number() == 2U);
    const Position rook_returned =
        black_rook_moved.play_uci("h2h1").play_uci("h7h8");
    CHECK(rook_returned.castling_rights() == "Qq");

    const Position corner_capture = Position::from_fen(
        "r3k2r/8/8/8/8/8/8/R3K2R b KQkq - 0 1")
                                        .play_uci("a8a1");
    CHECK(corner_capture.castling_rights() == "Kk");
    CHECK(corner_capture.halfmove_clock() == 0U);
    CHECK(corner_capture.fullmove_number() == 2U);
}

void test_en_passant() {
    const Position before = Position::from_fen(
        "4k3/3p4/8/4P3/8/8/8/4K3 b - - 0 1");
    const Position pushed = before.play_uci("d7d5");
    CHECK(pushed.en_passant_square().has_value());
    CHECK(*pushed.en_passant_square() == "d6");
    CHECK(has_move(pushed, "e5d6"));

    const Position captured = pushed.play_uci("e5d6");
    CHECK(captured.piece_at("d6") == 'P');
    CHECK(captured.piece_at("d5") == '.');
    CHECK(captured.piece_at("e5") == '.');
    CHECK(!captured.en_passant_square().has_value());
    CHECK(captured.halfmove_clock() == 0U);
    CHECK(captured.fullmove_number() == 2U);

    const Position discovered_check = Position::from_fen(
        "k7/8/8/4KPpr/8/8/8/8 w - g6 0 2");
    CHECK(!discovered_check.in_check());
    CHECK(!discovered_check.is_legal(Move::from_uci("f5g6")));
    CHECK(!has_move(discovered_check, "f5g6"));
    CHECK_THROWS(discovered_check.play_uci("f5g6"));
}

void test_promotions() {
    const Position white = Position::from_fen(
        "7k/P7/8/8/8/8/8/4K3 w - - 0 1");
    constexpr std::string_view white_promotions[] = {
        "a7a8q", "a7a8r", "a7a8b", "a7a8n",
    };
    constexpr char white_pieces[] = {'Q', 'R', 'B', 'N'};
    for (std::size_t index = 0; index < 4U; ++index) {
        CHECK(has_move(white, white_promotions[index]));
        CHECK(white.play_uci(white_promotions[index]).piece_at("a8") ==
              white_pieces[index]);
    }
    CHECK(!white.is_legal(Move::from_uci("a7a8")));
    CHECK_THROWS(white.play_uci("a7a8"));

    const Position black = Position::from_fen(
        "4k3/8/8/8/8/8/p7/7K b - - 0 1");
    constexpr std::string_view black_promotions[] = {
        "a2a1q", "a2a1r", "a2a1b", "a2a1n",
    };
    constexpr char black_pieces[] = {'q', 'r', 'b', 'n'};
    for (std::size_t index = 0; index < 4U; ++index) {
        CHECK(has_move(black, black_promotions[index]));
        const Position promoted = black.play_uci(black_promotions[index]);
        CHECK(promoted.piece_at("a1") == black_pieces[index]);
        CHECK(promoted.fullmove_number() == 2U);
    }

    const Position capture = Position::from_fen(
        "1r5k/P7/8/8/8/8/8/4K3 w - - 0 1");
    CHECK(has_move(capture, "a7b8q"));
    CHECK(has_move(capture, "a7b8r"));
    CHECK(has_move(capture, "a7b8b"));
    CHECK(has_move(capture, "a7b8n"));
}

void test_terminal_positions_and_material() {
    const Position mate = Position::from_fen(
        "7k/6Q1/6K1/8/8/8/8/8 b - - 0 1");
    CHECK(mate.in_check());
    CHECK(mate.legal_moves().empty());
    CHECK(mate.is_checkmate());
    CHECK(!mate.is_stalemate());

    const Position stalemate = Position::from_fen(
        "7k/5Q2/6K1/8/8/8/8/8 b - - 0 1");
    CHECK(!stalemate.in_check());
    CHECK(stalemate.legal_moves().empty());
    CHECK(!stalemate.is_checkmate());
    CHECK(stalemate.is_stalemate());

    CHECK(Position::from_fen("7k/8/8/8/8/8/8/K7 w - - 0 1")
              .is_insufficient_material());
    CHECK(Position::from_fen("7k/8/8/8/8/8/8/K1B5 w - - 0 1")
              .is_insufficient_material());
    CHECK(Position::from_fen("7k/8/8/8/8/8/8/KN6 w - - 0 1")
              .is_insufficient_material());
    CHECK(Position::from_fen("5b1k/8/8/8/8/8/8/K1B5 w - - 0 1")
              .is_insufficient_material());

    CHECK(!Position::from_fen("6bk/8/8/8/8/8/8/K1B5 w - - 0 1")
               .is_insufficient_material());
    CHECK(!Position::from_fen("7k/8/8/8/8/8/8/KNN5 w - - 0 1")
               .is_insufficient_material());
    CHECK(!Position::from_fen("7k/8/8/8/8/8/8/KR6 w - - 0 1")
               .is_insufficient_material());
    CHECK(!Position::from_fen("7k/8/8/8/8/8/P7/K7 w - - 0 1")
               .is_insufficient_material());
}

void test_san() {
    const Position initial = Position::initial();
    const Move e4 = Move::from_uci("e2e4");
    CHECK(initial.san(e4) == "e4");
    CHECK(initial.parse_san("e4") == e4);
    CHECK(initial.play_san("e4").fen() == initial.play(e4).fen());

    const Position capture = Position::from_fen(
        "4k3/8/8/3p4/4P3/8/8/4K3 w - - 0 1");
    CHECK(capture.san(Move::from_uci("e4d5")) == "exd5");
    CHECK(capture.parse_san("exd5") == Move::from_uci("e4d5"));

    const Position check = Position::from_fen(
        "4k3/8/8/8/8/3Q4/8/4K3 w - - 0 1");
    CHECK(check.san(Move::from_uci("d3b5")) == "Qb5+");
    CHECK(check.parse_san("Qb5+") == Move::from_uci("d3b5"));

    const Position mate = Position::from_fen(
        "7k/5Q2/6K1/8/8/8/8/8 w - - 0 1");
    CHECK(mate.san(Move::from_uci("f7g7")) == "Qg7#");
    CHECK(mate.play_san("Qg7#").is_checkmate());

    const Position castle = Position::from_fen(
        "r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1");
    CHECK(castle.san(Move::from_uci("e1g1")) == "O-O");
    CHECK(castle.san(Move::from_uci("e1c1")) == "O-O-O");
    CHECK(castle.parse_san("O-O") == Move::from_uci("e1g1"));
    CHECK(castle.parse_san("O-O-O") == Move::from_uci("e1c1"));

    const Position knights = Position::from_fen(
        "7k/8/8/8/8/8/8/1N3N1K w - - 0 1");
    CHECK(knights.san(Move::from_uci("b1d2")) == "Nbd2");
    CHECK(knights.san(Move::from_uci("f1d2")) == "Nfd2");
    CHECK(knights.parse_san("Nbd2") == Move::from_uci("b1d2"));
    CHECK_THROWS(knights.parse_san("Nd2"));

    const Position rooks = Position::from_fen(
        "6k1/8/8/8/8/4R3/8/4R1K1 w - - 0 1");
    CHECK(rooks.san(Move::from_uci("e1e2")) == "R1e2");
    CHECK(rooks.san(Move::from_uci("e3e2")) == "R3e2");

    const Position promotion = Position::from_fen(
        "7k/P7/8/8/8/8/8/4K3 w - - 0 1");
    CHECK(promotion.san(Move::from_uci("a7a8q")) == "a8=Q+");
    CHECK(promotion.parse_san("a8=Q+") == Move::from_uci("a7a8q"));

    const Position fools_mate = Position::initial()
                                    .play_san("f3")
                                    .play_san("e5")
                                    .play_san("g4");
    CHECK(fools_mate.san(Move::from_uci("d8h4")) == "Qh4#");
    CHECK(fools_mate.play_san("Qh4#").is_checkmate());

    CHECK_THROWS(initial.san(Move::from_uci("e2e5")));
    CHECK_THROWS(initial.parse_san("not-a-move"));
}

void test_perft() {
    const Position initial = Position::initial();
    CHECK_PERFT(initial, 0, 1U);
    CHECK_PERFT(initial, 1, 20U);
    CHECK_PERFT(initial, 2, 400U);
    CHECK_PERFT(initial, 3, 8'902U);
    CHECK_PERFT(initial, 4, 197'281U);

    const Position kiwipete = Position::from_fen(
        "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1");
    CHECK_PERFT(kiwipete, 1, 48U);
    CHECK_PERFT(kiwipete, 2, 2'039U);
    CHECK_PERFT(kiwipete, 3, 97'862U);

    const Position endgame = Position::from_fen(
        "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1");
    CHECK_PERFT(endgame, 1, 14U);
    CHECK_PERFT(endgame, 2, 191U);
    CHECK_PERFT(endgame, 3, 2'812U);
    CHECK_PERFT(endgame, 4, 43'238U);

    const Position castling_and_promotions = Position::from_fen(
        "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1");
    CHECK_PERFT(castling_and_promotions, 1, 6U);
    CHECK_PERFT(castling_and_promotions, 2, 264U);
    CHECK_PERFT(castling_and_promotions, 3, 9'467U);

    const Position tactical = Position::from_fen(
        "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8");
    CHECK_PERFT(tactical, 1, 44U);
    CHECK_PERFT(tactical, 2, 1'486U);
    CHECK_PERFT(tactical, 3, 62'379U);

    const Position middlegame = Position::from_fen(
        "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10");
    CHECK_PERFT(middlegame, 1, 46U);
    CHECK_PERFT(middlegame, 2, 2'079U);
    CHECK_PERFT(middlegame, 3, 89'890U);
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
    run_test("move notation", test_move_notation);
    run_test("initial position and coordinates",
             test_initial_position_and_coordinates);
    run_test("FEN round trip and validation", test_fen_round_trip_and_validation);
    run_test("basic move generation", test_basic_move_generation);
    run_test("immutable transitions and clocks",
             test_immutable_transitions_and_clocks);
    run_test("check, pins and double check", test_check_pins_and_double_check);
    run_test("castling", test_castling);
    run_test("en passant", test_en_passant);
    run_test("promotions", test_promotions);
    run_test("terminal positions and material",
             test_terminal_positions_and_material);
    run_test("SAN", test_san);
    run_test("perft", test_perft);

    if (failures != 0) {
        std::cerr << "position_test: " << failures << " failure";
        if (failures != 1) {
            std::cerr << 's';
        }
        std::cerr << '\n';
        return 1;
    }

    std::cout << "position_test: all checks passed\n";
    return 0;
}
