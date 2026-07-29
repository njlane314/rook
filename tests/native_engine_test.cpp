#include "rook/native_engine.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <set>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr std::string_view initial_fen =
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

class TestSuite final {
  public:
    void check(const bool condition, const std::string& message) {
        ++checks_;
        if (!condition) {
            ++failures_;
            std::cerr << "not ok " << checks_ << " - " << message << '\n';
        }
    }

    template <typename Exception, typename Function>
    void check_throws(Function&& function, const std::string& message) {
        bool caught = false;
        try {
            std::forward<Function>(function)();
        } catch (const Exception&) {
            caught = true;
        } catch (...) {
        }
        check(caught, message);
    }

    [[nodiscard]] int finish() const {
        if (failures_ == 0) {
            std::cout << "native engine: " << checks_ << " checks passed\n";
            return EXIT_SUCCESS;
        }
        std::cerr << "native engine: " << failures_ << " of " << checks_
                  << " checks failed\n";
        return EXIT_FAILURE;
    }

  private:
    int checks_ = 0;
    int failures_ = 0;
};

[[nodiscard]] rook::AnalysisRequest request(
    const std::string_view fen = initial_fen,
    const int depth = 2,
    const int multi_pv = 3) {
    rook::AnalysisRequest result;
    result.id = 41;
    result.position_hash = 0x1234U;
    result.fen = std::string(fen);
    result.depth = depth;
    result.multi_pv = multi_pv;
    return result;
}

[[nodiscard]] bool legal_line(const rook::Position& root,
                              const std::vector<std::string>& moves) {
    rook::Position position = root;
    try {
        for (const auto& text : moves) {
            position = position.play(position.parse_uci(text));
        }
    } catch (const std::invalid_argument&) {
        return false;
    }
    return true;
}

[[nodiscard]] bool same_score(const rook::AnalysisScore& left,
                              const rook::AnalysisScore& right) {
    return left.kind == right.kind && left.value == right.value;
}

void check_limits_and_interface(TestSuite& suite) {
    const rook::NativeEngine engine;
    suite.check(engine.available(), "native engine is always available");
    suite.check(engine.identity() == "ROOK Native Engine 1",
                "native engine has a stable identity");
    suite.check(engine.limits() == rook::NativeEngineLimits{},
                "native engine reports its configured limits");

    suite.check_throws<std::invalid_argument>(
        [] { static_cast<void>(rook::NativeEngine{{0, 1}}); },
        "zero depth limit is rejected");
    suite.check_throws<std::invalid_argument>(
        [] { static_cast<void>(rook::NativeEngine{{33, 1}}); },
        "unsafe depth limit is rejected");
    suite.check_throws<std::invalid_argument>(
        [] { static_cast<void>(rook::NativeEngine{{1, 0}}); },
        "zero node limit is rejected");
    suite.check_throws<std::invalid_argument>(
        [] {
            static_cast<void>(
                rook::NativeEngine{{1, 100'000'001}});
        },
        "unsafe node limit is rejected");

    std::unique_ptr<rook::Analyser> analyser =
        std::make_unique<rook::NativeEngine>(rook::NativeEngineLimits{1, 100});
    const auto result = analyser->analyse(request(initial_fen, 1, 1), {});
    suite.check(!result.best_move.empty(),
                "native engine works through the Analyser interface");
}

void check_evaluation(TestSuite& suite) {
    const rook::NativeEngine engine;
    const auto white_queen = engine.evaluate(rook::Position::from_fen(
        "4k3/8/8/8/8/8/Q7/4K3 w - - 0 1"));
    const auto black_view = engine.evaluate(rook::Position::from_fen(
        "4k3/8/8/8/8/8/Q7/4K3 b - - 0 1"));
    suite.check(white_queen.material == 900,
                "material evaluation counts the extra white queen");
    suite.check(black_view.material == -white_queen.material,
                "material evaluation follows the side to move");
    suite.check(black_view.total == -white_queen.total,
                "all evaluation terms follow the side to move");

    const auto central_knight = engine.evaluate(rook::Position::from_fen(
        "7k/8/8/8/3N4/8/8/K7 w - - 0 1"));
    const auto rim_knight = engine.evaluate(rook::Position::from_fen(
        "7k/8/8/8/8/8/N7/K7 w - - 0 1"));
    suite.check(central_knight.piece_square > rim_knight.piece_square,
                "piece-square evaluation rewards a central knight");

    const auto open_rook = engine.evaluate(rook::Position::from_fen(
        "7k/8/8/8/3R4/8/PP4PP/K7 w - - 0 1"));
    const auto boxed_rook = engine.evaluate(rook::Position::from_fen(
        "7k/8/8/3P4/2PRP3/3P4/8/K7 w - - 0 1"));
    suite.check(open_rook.mobility > boxed_rook.mobility,
                "mobility evaluation rewards an open rook");

    const auto shielded_king = engine.evaluate(rook::Position::from_fen(
        "r3k2r/8/8/8/8/8/5PPP/6K1 w kq - 0 1"));
    const auto exposed_king = engine.evaluate(rook::Position::from_fen(
        "r3k2r/8/8/8/5PPP/8/8/6K1 w kq - 0 1"));
    suite.check(shielded_king.king_safety > exposed_king.king_safety,
                "king evaluation rewards an immediate pawn shield");
    suite.check(white_queen.total == white_queen.material +
                                         white_queen.piece_square +
                                         white_queen.mobility +
                                         white_queen.king_safety,
                "evaluation provenance adds to the reported total");
}

void check_determinism_and_principal_variations(TestSuite& suite) {
    const rook::NativeEngine engine{{3, 100'000}};
    const auto work = request(initial_fen, 3, 3);
    const auto first = engine.search(work);
    const auto second = engine.search(work);
    suite.check(first.provenance == second.provenance,
                "repeated search has deterministic provenance and node count");
    suite.check(first.analysis.best_move == second.analysis.best_move,
                "repeated search selects the same best move");
    suite.check(first.analysis.lines.size() == 3U,
                "MultiPV returns the requested number of root lines");
    suite.check(first.analysis.lines.size() == second.analysis.lines.size(),
                "repeated search returns the same line count");
    suite.check(first.provenance.completed_depth == 3,
                "search completes each iterative-deepening depth");
    suite.check(first.provenance.nodes > 0U &&
                    first.provenance.nodes <= 100'000U,
                "search reports a bounded positive node count");

    const rook::Position root = rook::Position::initial();
    for (std::size_t index = 0; index < first.analysis.lines.size(); ++index) {
        const auto& line = first.analysis.lines[index];
        const auto& repeated = second.analysis.lines[index];
        suite.check(line.rank == static_cast<int>(index) + 1,
                    "MultiPV ranks are consecutive");
        suite.check(line.depth == 3,
                    "each MultiPV line records the completed depth");
        suite.check(!line.moves.empty() && legal_line(root, line.moves),
                    "each principal variation is legal from the root");
        suite.check(line.moves == repeated.moves &&
                        same_score(line.score, repeated.score),
                    "repeated search returns identical scored variations");
        if (index > 0U) {
            const auto& previous = first.analysis.lines[index - 1U].score;
            suite.check(previous.kind == rook::ScoreKind::centipawns &&
                            line.score.kind == rook::ScoreKind::centipawns &&
                            previous.value >= line.score.value,
                        "MultiPV centipawn lines are sorted by score");
        }
    }
    suite.check(first.analysis.best_move ==
                    first.analysis.lines.front().moves.front(),
                "best move agrees with the first principal variation");
}

void check_root_restriction(TestSuite& suite) {
    const rook::NativeEngine engine{{2, 10'000}};
    auto restricted = request(initial_fen, 2, 2);
    restricted.search_moves = {"d2d4", "e2e4"};
    const auto result = engine.search(restricted);
    const std::set<std::string> allowed{"d2d4", "e2e4"};
    std::set<std::string> observed;
    for (const auto& line : result.analysis.lines) {
        if (!line.moves.empty()) {
            observed.insert(line.moves.front());
        }
    }
    suite.check(observed == allowed,
                "restricted MultiPV scores every requested root move");
    suite.check(allowed.contains(result.analysis.best_move),
                "restricted best move stays inside the root set");
    suite.check(result.analysis.request.search_moves ==
                    restricted.search_moves,
                "result records canonical root restrictions");

    auto single = request(initial_fen, 2, 3);
    single.search_moves = {"a2a3"};
    const auto single_result = engine.search(single);
    suite.check(single_result.analysis.lines.size() == 1U &&
                    single_result.analysis.best_move == "a2a3",
                "MultiPV is capped by the restricted root set");

    auto illegal = request(initial_fen, 1, 1);
    illegal.search_moves = {"e2e5"};
    suite.check_throws<std::invalid_argument>(
        [&] { static_cast<void>(engine.search(illegal)); },
        "illegal root restrictions are rejected");

    auto duplicate = request(initial_fen, 1, 2);
    duplicate.search_moves = {"e2e4", "e2e4"};
    suite.check_throws<std::invalid_argument>(
        [&] { static_cast<void>(engine.search(duplicate)); },
        "duplicate root restrictions are rejected");
}

void check_terminal_positions(TestSuite& suite) {
    const rook::NativeEngine engine{{2, 10'000}};
    constexpr std::string_view mate_in_one =
        "7k/5Q2/6K1/8/8/8/8/8 w - - 0 1";
    const auto mating = engine.search(request(mate_in_one, 1, 3));
    suite.check(!mating.analysis.best_move.empty(),
                "mate-in-one search returns a best move");
    suite.check(mating.analysis.lines.front().score.kind ==
                        rook::ScoreKind::mate &&
                    mating.analysis.lines.front().score.value == 1,
                "mate-in-one search reports mate in one");
    const rook::Position before_mate = rook::Position::from_fen(mate_in_one);
    const rook::Position after_mate =
        before_mate.play_uci(mating.analysis.best_move);
    suite.check(after_mate.is_checkmate(),
                "mate score is backed by an actual checkmate move");
    suite.check(legal_line(before_mate, mating.analysis.lines.front().moves),
                "mating principal variation is legal");

    constexpr std::string_view checkmate =
        "7k/6Q1/6K1/8/8/8/8/8 b - - 0 1";
    const auto mated = engine.search(request(checkmate, 2, 3));
    suite.check(mated.analysis.best_move.empty() &&
                    mated.analysis.lines.size() == 1U &&
                    mated.analysis.lines.front().moves.empty(),
                "checkmated root has no fabricated move");
    suite.check(mated.analysis.lines.front().score.kind ==
                        rook::ScoreKind::mate &&
                    mated.analysis.lines.front().score.value <= 0,
                "checkmated root reports a terminal mate score");

    constexpr std::string_view stalemate =
        "7k/5Q2/6K1/8/8/8/8/8 b - - 0 1";
    const auto drawn = engine.search(request(stalemate, 2, 3));
    suite.check(drawn.analysis.best_move.empty() &&
                    drawn.analysis.lines.size() == 1U &&
                    drawn.analysis.lines.front().moves.empty(),
                "stalemated root has no fabricated move");
    suite.check(drawn.analysis.lines.front().score.kind ==
                        rook::ScoreKind::centipawns &&
                    drawn.analysis.lines.front().score.value == 0,
                "stalemate is scored as a draw");

    constexpr std::string_view dead_position =
        "7k/8/8/8/8/8/8/K7 w - - 0 1";
    const auto dead = engine.search(request(dead_position, 2, 3));
    suite.check(dead.analysis.best_move.empty() &&
                    dead.analysis.lines.front().moves.empty() &&
                    dead.analysis.lines.front().score.value == 0,
                "an insufficient-material root has no fabricated move");

    constexpr std::string_view automatic_draw =
        "7k/8/8/8/8/8/8/R3K3 w - - 150 1";
    const auto seventy_five = engine.search(request(automatic_draw, 2, 3));
    suite.check(seventy_five.analysis.best_move.empty() &&
                    seventy_five.analysis.lines.front().moves.empty() &&
                    seventy_five.analysis.lines.front().score.value == 0,
                "the automatic 75-move draw is applied at the root");
}

void check_limits_cancellation_and_provenance(TestSuite& suite) {
    const rook::NativeEngine depth_limited{{2, 500}};
    const auto bounded = depth_limited.search(request(initial_fen, 8, 3));
    suite.check(bounded.provenance.requested_depth == 8 &&
                    bounded.provenance.target_depth == 2 &&
                    bounded.provenance.completed_depth <= 2,
                "configured depth is a hard search bound");
    suite.check(bounded.provenance.nodes <= 500U,
                "configured node count is a hard search bound");

    const rook::NativeEngine one_node{{4, 1}};
    const auto partial = one_node.search(request(initial_fen, 4, 3));
    suite.check(partial.provenance.node_limit_reached &&
                    partial.provenance.nodes == 1U &&
                    partial.provenance.completed_depth == 0,
                "node exhaustion discards an incomplete iteration");
    suite.check(partial.analysis.lines.size() == 3U &&
                    !partial.analysis.best_move.empty(),
                "node exhaustion retains legal depth-zero root choices");
    for (const auto& line : partial.analysis.lines) {
        suite.check(legal_line(rook::Position::initial(), line.moves),
                    "node-limited fallback line remains legal");
    }

    std::stop_source stop;
    static_cast<void>(stop.request_stop());
    const auto cancelled = depth_limited.search(
        request(initial_fen, 2, 3), stop.get_token());
    suite.check(cancelled.analysis.cancelled &&
                    cancelled.provenance.cancelled &&
                    cancelled.provenance.nodes == 0U,
                "pre-cancelled search performs no work");
    suite.check(cancelled.analysis.lines.empty() &&
                    cancelled.analysis.best_move.empty(),
                "pre-cancelled search returns no speculative line");

    suite.check(bounded.provenance.engine == depth_limited.identity() &&
                    bounded.provenance.algorithm ==
                        "deterministic iterative negamax alpha-beta",
                "typed provenance names the engine and algorithm");
    suite.check(bounded.analysis.engine.find("depth ") != std::string::npos &&
                    bounded.analysis.engine.find("nodes ") != std::string::npos,
                "generic AnalysisResult preserves depth and node provenance");
}

void check_tactical_capture(TestSuite& suite) {
    const rook::NativeEngine engine{{1, 1'000}};
    constexpr std::string_view fen =
        "4k3/8/8/8/8/8/4q3/4R1K1 w - - 0 1";
    const auto result = engine.search(request(fen, 1, 1));
    suite.check(result.analysis.best_move == "e1e2",
                "one-ply material search captures a hanging queen");
    suite.check(legal_line(rook::Position::from_fen(fen),
                           result.analysis.lines.front().moves),
                "tactical principal variation is legal");
}

}  // namespace

int main() {
    TestSuite suite;
    check_limits_and_interface(suite);
    check_evaluation(suite);
    check_determinism_and_principal_variations(suite);
    check_root_restriction(suite);
    check_terminal_positions(suite);
    check_limits_cancellation_and_provenance(suite);
    check_tactical_capture(suite);
    return suite.finish();
}
