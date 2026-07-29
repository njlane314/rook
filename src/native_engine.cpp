#include "rook/native_engine.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace rook {

namespace {

constexpr int mate_score = 30'000;
constexpr int maximum_static_score = 20'000;
constexpr int supported_maximum_depth = 32;
constexpr std::uint64_t supported_maximum_nodes = 100'000'000;
constexpr std::string_view engine_name = "ROOK Native Engine 1";
constexpr std::string_view algorithm_name =
    "deterministic iterative negamax alpha-beta";

struct RootLine final {
    int score = 0;
    std::vector<std::string> moves;
};

struct OrderedMove final {
    Move move;
    Position next;
    std::string uci;
    int priority = 0;
};

struct NodeResult final {
    int score = 0;
    std::vector<std::string> moves;
    bool complete = false;
};

struct SearchContext final {
    const NativeEngine& engine;
    NativeEngineLimits limits;
    std::stop_token stop_token;
    std::uint64_t nodes = 0;
    bool node_limit_reached = false;
    bool cancelled = false;

    [[nodiscard]] bool stopped() {
        if (stop_token.stop_requested()) {
            cancelled = true;
            return true;
        }
        return false;
    }

    [[nodiscard]] bool enter_node() {
        if (stopped()) {
            return false;
        }
        if (nodes >= limits.maximum_nodes) {
            node_limit_reached = true;
            return false;
        }
        ++nodes;
        return true;
    }
};

[[nodiscard]] bool is_white_piece(const char piece) noexcept {
    return piece >= 'A' && piece <= 'Z';
}

[[nodiscard]] bool is_black_piece(const char piece) noexcept {
    return piece >= 'a' && piece <= 'z';
}

[[nodiscard]] bool is_piece(const char piece) noexcept {
    return is_white_piece(piece) || is_black_piece(piece);
}

[[nodiscard]] bool is_colour(const char piece, const Colour colour) noexcept {
    return colour == Colour::white ? is_white_piece(piece)
                                   : is_black_piece(piece);
}

[[nodiscard]] char lower_piece(const char piece) noexcept {
    return is_white_piece(piece) ? static_cast<char>(piece - 'A' + 'a') : piece;
}

[[nodiscard]] int material_value(const char piece) noexcept {
    switch (lower_piece(piece)) {
        case 'p':
            return 100;
        case 'n':
            return 320;
        case 'b':
            return 330;
        case 'r':
            return 500;
        case 'q':
            return 900;
        default:
            return 0;
    }
}

[[nodiscard]] int move_piece_value(const char piece) noexcept {
    if (lower_piece(piece) == 'k') {
        return 20'000;
    }
    return material_value(piece);
}

[[nodiscard]] int promotion_value(const PieceType piece) noexcept {
    switch (piece) {
        case PieceType::knight:
            return 320;
        case PieceType::bishop:
            return 330;
        case PieceType::rook:
            return 500;
        case PieceType::queen:
            return 900;
        default:
            return 0;
    }
}

[[nodiscard]] char board_piece(const Position& position,
                               const int file,
                               const int rank) {
    if (file < 0 || file >= 8 || rank < 0 || rank >= 8) {
        return '\0';
    }
    return position.piece_at(file, rank + 1);
}

[[nodiscard]] int centre_distance(const int file, const int rank) noexcept {
    return std::abs(2 * file - 7) + std::abs(2 * rank - 7);
}

[[nodiscard]] int piece_square_value(const char piece,
                                     const int file,
                                     const int rank,
                                     const bool endgame) noexcept {
    const int relative_rank = is_white_piece(piece) ? rank : 7 - rank;
    const int distance = centre_distance(file, rank);
    switch (lower_piece(piece)) {
        case 'p':
            return 8 * relative_rank - distance;
        case 'n':
            return 32 - 4 * distance;
        case 'b':
            return 20 - 2 * distance;
        case 'r':
            return 2 * relative_rank - std::abs(2 * file - 7);
        case 'q':
            return 12 - distance;
        case 'k':
            if (endgame) {
                return 28 - 3 * distance;
            }
            if (relative_rank == 0 && (file == 2 || file == 6)) {
                return 24;
            }
            return -6 * relative_rank - 2 * (7 - std::abs(2 * file - 7));
        default:
            return 0;
    }
}

[[nodiscard]] int pseudo_mobility_for(const Position& position,
                                      const Colour colour) {
    constexpr std::array<std::array<int, 2>, 8> knight_offsets{{
        {{-2, -1}}, {{-2, 1}}, {{-1, -2}}, {{-1, 2}},
        {{1, -2}},  {{1, 2}},  {{2, -1}},  {{2, 1}},
    }};
    constexpr std::array<std::array<int, 2>, 8> king_offsets{{
        {{-1, -1}}, {{-1, 0}}, {{-1, 1}}, {{0, -1}},
        {{0, 1}},   {{1, -1}}, {{1, 0}},  {{1, 1}},
    }};
    constexpr std::array<std::array<int, 2>, 4> bishop_directions{{
        {{-1, -1}}, {{-1, 1}}, {{1, -1}}, {{1, 1}},
    }};
    constexpr std::array<std::array<int, 2>, 4> rook_directions{{
        {{-1, 0}}, {{0, -1}}, {{0, 1}}, {{1, 0}},
    }};

    int result = 0;
    for (int rank = 0; rank < 8; ++rank) {
        for (int file = 0; file < 8; ++file) {
            const char piece = board_piece(position, file, rank);
            if (!is_colour(piece, colour)) {
                continue;
            }

            const auto count_step = [&](const int to_file, const int to_rank) {
                if (to_file < 0 || to_file >= 8 || to_rank < 0 ||
                    to_rank >= 8) {
                    return;
                }
                const char target = board_piece(position, to_file, to_rank);
                if (target == '.' || !is_colour(target, colour)) {
                    ++result;
                }
            };
            const auto count_ray = [&](const int file_step,
                                       const int rank_step) {
                int to_file = file + file_step;
                int to_rank = rank + rank_step;
                while (to_file >= 0 && to_file < 8 && to_rank >= 0 &&
                       to_rank < 8) {
                    const char target = board_piece(position, to_file, to_rank);
                    if (target == '.') {
                        ++result;
                    } else {
                        if (!is_colour(target, colour)) {
                            ++result;
                        }
                        break;
                    }
                    to_file += file_step;
                    to_rank += rank_step;
                }
            };

            switch (lower_piece(piece)) {
                case 'p': {
                    const int direction = colour == Colour::white ? 1 : -1;
                    if (rank + direction >= 0 && rank + direction < 8 &&
                        board_piece(position, file, rank + direction) == '.') {
                        ++result;
                    }
                    for (const int file_step : {-1, 1}) {
                        const char target =
                            board_piece(position, file + file_step,
                                        rank + direction);
                        if (is_piece(target) && !is_colour(target, colour)) {
                            ++result;
                        }
                    }
                    break;
                }
                case 'n':
                    for (const auto& offset : knight_offsets) {
                        count_step(file + offset[0], rank + offset[1]);
                    }
                    break;
                case 'b':
                    for (const auto& direction : bishop_directions) {
                        count_ray(direction[0], direction[1]);
                    }
                    break;
                case 'r':
                    for (const auto& direction : rook_directions) {
                        count_ray(direction[0], direction[1]);
                    }
                    break;
                case 'q':
                    for (const auto& direction : bishop_directions) {
                        count_ray(direction[0], direction[1]);
                    }
                    for (const auto& direction : rook_directions) {
                        count_ray(direction[0], direction[1]);
                    }
                    break;
                case 'k':
                    for (const auto& offset : king_offsets) {
                        count_step(file + offset[0], rank + offset[1]);
                    }
                    break;
                default:
                    break;
            }
        }
    }
    return result;
}

[[nodiscard]] int king_safety_for(const Position& position,
                                  const Colour colour) {
    int king_file = -1;
    int king_rank = -1;
    const char king = colour == Colour::white ? 'K' : 'k';
    const char pawn = colour == Colour::white ? 'P' : 'p';
    for (int rank = 0; rank < 8; ++rank) {
        for (int file = 0; file < 8; ++file) {
            if (board_piece(position, file, rank) == king) {
                king_file = file;
                king_rank = rank;
            }
        }
    }
    if (king_file < 0) {
        return 0;
    }

    int result = 0;
    const int direction = colour == Colour::white ? 1 : -1;
    for (int file = std::max(0, king_file - 1);
         file <= std::min(7, king_file + 1); ++file) {
        if (board_piece(position, file, king_rank + direction) == pawn) {
            result += 10;
        }
        bool has_friendly_pawn = false;
        for (int rank = 0; rank < 8; ++rank) {
            if (board_piece(position, file, rank) == pawn) {
                has_friendly_pawn = true;
                break;
            }
        }
        if (!has_friendly_pawn) {
            result -= 8;
        }
    }

    const int home_rank = colour == Colour::white ? 0 : 7;
    if (king_rank == home_rank && (king_file == 2 || king_file == 6)) {
        result += 18;
    }
    if (position.in_check(colour)) {
        result -= 35;
    }
    return result;
}

[[nodiscard]] std::vector<OrderedMove> ordered_moves(
    const Position& position,
    const std::vector<Move>& moves) {
    std::vector<OrderedMove> result;
    result.reserve(moves.size());
    for (const auto& move : moves) {
        const int from_file = move.from() % 8;
        const int from_rank = move.from() / 8;
        const int to_file = move.to() % 8;
        const int to_rank = move.to() / 8;
        const char moving = board_piece(position, from_file, from_rank);
        char captured = board_piece(position, to_file, to_rank);
        if (captured == '.' && lower_piece(moving) == 'p' &&
            from_file != to_file) {
            captured = is_white_piece(moving) ? 'p' : 'P';
        }
        const Position next = position.play(move);
        int priority = 0;
        if (is_piece(captured)) {
            priority += 10 * move_piece_value(captured) -
                        move_piece_value(moving);
        }
        priority += 8 * promotion_value(move.promotion());
        if (next.in_check()) {
            priority += 80;
        }
        result.push_back(OrderedMove{move, next, move.uci(), priority});
    }
    std::sort(result.begin(), result.end(), [](const OrderedMove& left,
                                                const OrderedMove& right) {
        if (left.priority != right.priority) {
            return left.priority > right.priority;
        }
        return left.uci < right.uci;
    });
    return result;
}

[[nodiscard]] int terminal_or_static_score(const NativeEngine& engine,
                                           const Position& position,
                                           const int ply) {
    const auto moves = position.legal_moves();
    if (moves.empty()) {
        return position.in_check() ? -mate_score + ply : 0;
    }
    if (position.is_insufficient_material() ||
        position.halfmove_clock() >= 150U) {
        return 0;
    }
    return engine.evaluate(position).total;
}

[[nodiscard]] NodeResult negamax(const Position& position,
                                 const int depth,
                                 const int ply,
                                 int alpha,
                                 const int beta,
                                 SearchContext& context) {
    if (!context.enter_node()) {
        return {};
    }

    const auto legal_moves = position.legal_moves();
    if (legal_moves.empty()) {
        return NodeResult{position.in_check() ? -mate_score + ply : 0, {}, true};
    }
    if (position.is_insufficient_material() ||
        position.halfmove_clock() >= 150U) {
        return NodeResult{0, {}, true};
    }
    if (depth <= 0) {
        return NodeResult{context.engine.evaluate(position).total, {}, true};
    }

    int best_score = -mate_score;
    std::vector<std::string> best_moves;
    const auto moves = ordered_moves(position, legal_moves);
    for (const auto& candidate : moves) {
        if (context.stopped()) {
            return {};
        }
        auto child = negamax(candidate.next, depth - 1, ply + 1,
                             -beta, -alpha, context);
        if (!child.complete) {
            return {};
        }
        const int score = -child.score;
        if (score > best_score) {
            best_score = score;
            best_moves.clear();
            best_moves.push_back(candidate.uci);
            best_moves.insert(best_moves.end(), child.moves.begin(),
                              child.moves.end());
        }
        alpha = std::max(alpha, score);
        if (alpha >= beta) {
            break;
        }
    }
    return NodeResult{best_score, std::move(best_moves), true};
}

void sort_root_lines(std::vector<RootLine>& lines) {
    std::sort(lines.begin(), lines.end(), [](const RootLine& left,
                                             const RootLine& right) {
        if (left.score != right.score) {
            return left.score > right.score;
        }
        return left.moves.front() < right.moves.front();
    });
}

[[nodiscard]] AnalysisScore analysis_score(const int score) noexcept {
    if (score >= mate_score - supported_maximum_depth - 1) {
        const int plies = mate_score - score;
        return AnalysisScore{ScoreKind::mate, (plies + 1) / 2};
    }
    if (score <= -mate_score + supported_maximum_depth + 1) {
        const int plies = mate_score + score;
        return AnalysisScore{ScoreKind::mate, -(plies + 1) / 2};
    }
    return AnalysisScore{ScoreKind::centipawns, score};
}

[[nodiscard]] std::vector<AnalysisLine> make_analysis_lines(
    const std::vector<RootLine>& root_lines,
    const int depth,
    const int multi_pv) {
    const auto count = std::min(root_lines.size(),
                                static_cast<std::size_t>(multi_pv));
    std::vector<AnalysisLine> result;
    result.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        AnalysisLine line;
        line.rank = static_cast<int>(index) + 1;
        line.depth = depth;
        line.score = analysis_score(root_lines[index].score);
        line.moves = root_lines[index].moves;
        result.push_back(std::move(line));
    }
    return result;
}

[[nodiscard]] std::string provenance_text(
    const NativeSearchProvenance& provenance) {
    std::ostringstream output;
    output << provenance.engine << "; " << provenance.algorithm << "; depth "
           << provenance.completed_depth << '/' << provenance.target_depth
           << "; nodes " << provenance.nodes << '/'
           << provenance.limits.maximum_nodes << "; status ";
    if (provenance.cancelled) {
        output << "cancelled";
    } else if (provenance.node_limit_reached) {
        output << "node-limit";
    } else {
        output << "complete";
    }
    return output.str();
}

}  // namespace

NativeEngine::NativeEngine(const NativeEngineLimits limits) : limits_(limits) {
    if (limits_.maximum_depth < 1 ||
        limits_.maximum_depth > supported_maximum_depth) {
        throw std::invalid_argument("native engine depth limit is invalid");
    }
    if (limits_.maximum_nodes < 1 ||
        limits_.maximum_nodes > supported_maximum_nodes) {
        throw std::invalid_argument("native engine node limit is invalid");
    }
}

bool NativeEngine::available() const noexcept { return true; }

std::string NativeEngine::identity() const { return std::string(engine_name); }

NativeEngineLimits NativeEngine::limits() const noexcept { return limits_; }

NativeEvaluation NativeEngine::evaluate(const Position& position) const {
    int material = 0;
    int piece_square = 0;
    int non_pawn_material = 0;
    for (int rank = 0; rank < 8; ++rank) {
        for (int file = 0; file < 8; ++file) {
            const char piece = board_piece(position, file, rank);
            if (!is_piece(piece)) {
                continue;
            }
            const int sign = is_white_piece(piece) ? 1 : -1;
            material += sign * material_value(piece);
            if (lower_piece(piece) != 'p' && lower_piece(piece) != 'k') {
                non_pawn_material += material_value(piece);
            }
        }
    }

    const bool endgame = non_pawn_material <= 2'000;
    for (int rank = 0; rank < 8; ++rank) {
        for (int file = 0; file < 8; ++file) {
            const char piece = board_piece(position, file, rank);
            if (!is_piece(piece)) {
                continue;
            }
            const int sign = is_white_piece(piece) ? 1 : -1;
            piece_square +=
                sign * piece_square_value(piece, file, rank, endgame);
        }
    }

    const int mobility =
        2 * (pseudo_mobility_for(position, Colour::white) -
             pseudo_mobility_for(position, Colour::black));
    const int king_safety = king_safety_for(position, Colour::white) -
                            king_safety_for(position, Colour::black);
    const int perspective =
        position.side_to_move() == Colour::white ? 1 : -1;

    NativeEvaluation result;
    result.material = perspective * material;
    result.piece_square = perspective * piece_square;
    result.mobility = perspective * mobility;
    result.king_safety = perspective * king_safety;
    result.total = std::clamp(result.material + result.piece_square +
                                  result.mobility + result.king_safety,
                              -maximum_static_score, maximum_static_score);
    return result;
}

NativeSearchResult NativeEngine::search(const AnalysisRequest& request,
                                        const std::stop_token stop_token) const {
    if (request.fen.empty() || request.depth < 1 || request.depth > 128 ||
        request.multi_pv < 1 || request.multi_pv > 32 ||
        request.search_moves.size() > 32U) {
        throw std::invalid_argument("invalid native analysis request");
    }

    const Position position = Position::from_fen(request.fen);
    std::vector<Move> root_moves;
    std::vector<std::string> canonical_search_moves;
    if (request.search_moves.empty()) {
        root_moves = position.legal_moves();
    } else {
        root_moves.reserve(request.search_moves.size());
        canonical_search_moves.reserve(request.search_moves.size());
        for (const auto& text : request.search_moves) {
            const Move move = position.parse_uci(text);
            const std::string canonical = move.uci();
            if (std::find(canonical_search_moves.begin(),
                          canonical_search_moves.end(), canonical) !=
                canonical_search_moves.end()) {
                throw std::invalid_argument("duplicate native root search move");
            }
            root_moves.push_back(move);
            canonical_search_moves.push_back(canonical);
        }
    }

    NativeSearchResult result;
    result.analysis.request = request;
    result.analysis.request.search_moves = canonical_search_moves;
    result.provenance.engine = identity();
    result.provenance.algorithm = std::string(algorithm_name);
    result.provenance.limits = limits_;
    result.provenance.requested_depth = request.depth;
    result.provenance.target_depth = std::min(request.depth,
                                              limits_.maximum_depth);

    if (stop_token.stop_requested()) {
        result.provenance.cancelled = true;
        result.analysis.cancelled = true;
        result.analysis.engine = provenance_text(result.provenance);
        return result;
    }

    if (root_moves.empty() || position.is_insufficient_material() ||
        position.halfmove_clock() >= 150U) {
        RootLine terminal;
        terminal.score = root_moves.empty() && position.in_check()
                             ? -mate_score
                             : 0;
        result.analysis.lines = make_analysis_lines({terminal}, 0, 1);
        result.analysis.engine = provenance_text(result.provenance);
        return result;
    }

    const auto ordered_roots = ordered_moves(position, root_moves);
    std::vector<RootLine> completed_lines;
    completed_lines.reserve(ordered_roots.size());
    for (const auto& candidate : ordered_roots) {
        completed_lines.push_back(RootLine{
            -terminal_or_static_score(*this, candidate.next, 1),
            {candidate.uci},
        });
    }
    sort_root_lines(completed_lines);

    SearchContext context{*this, limits_, stop_token};
    for (int depth = 1; depth <= result.provenance.target_depth; ++depth) {
        std::vector<RootLine> iteration;
        iteration.reserve(ordered_roots.size());
        bool complete = true;
        for (const auto& candidate : ordered_roots) {
            if (context.stopped()) {
                complete = false;
                break;
            }
            auto child = negamax(candidate.next, depth - 1, 1,
                                 -mate_score, mate_score, context);
            if (!child.complete) {
                complete = false;
                break;
            }
            RootLine line;
            line.score = -child.score;
            line.moves.push_back(candidate.uci);
            line.moves.insert(line.moves.end(), child.moves.begin(),
                              child.moves.end());
            iteration.push_back(std::move(line));
        }
        if (!complete) {
            break;
        }
        sort_root_lines(iteration);
        completed_lines = std::move(iteration);
        result.provenance.completed_depth = depth;
    }

    result.provenance.nodes = context.nodes;
    result.provenance.node_limit_reached = context.node_limit_reached;
    result.provenance.cancelled = context.cancelled;
    result.analysis.cancelled = context.cancelled;
    result.analysis.lines = make_analysis_lines(
        completed_lines, result.provenance.completed_depth, request.multi_pv);
    if (!result.analysis.lines.empty()) {
        result.analysis.best_move = result.analysis.lines.front().moves.front();
    }
    result.analysis.engine = provenance_text(result.provenance);
    return result;
}

AnalysisResult NativeEngine::analyse(const AnalysisRequest& request,
                                     const std::stop_token stop_token) {
    return search(request, stop_token).analysis;
}

}  // namespace rook
