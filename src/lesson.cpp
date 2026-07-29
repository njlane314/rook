#include "rook/lesson.hpp"

#include "rook/corpus.hpp"
#include "rook/position.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <stdexcept>

namespace rook {

namespace {

std::string lower_case(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](const char ch) {
        return static_cast<char>(
            std::tolower(static_cast<unsigned char>(ch)));
    });
    return value;
}

std::string piece_name(const char piece) {
    switch (static_cast<char>(
        std::tolower(static_cast<unsigned char>(piece)))) {
        case 'p':
            return "pawn";
        case 'n':
            return "knight";
        case 'b':
            return "bishop";
        case 'r':
            return "rook";
        case 'q':
            return "queen";
        case 'k':
            return "king";
        default:
            return "piece";
    }
}

std::string corpus_phase(const Position& position, const std::size_t ply) {
    if (ply < 20) {
        return "opening";
    }
    int non_pawn_material = 0;
    for (int rank = 1; rank <= 8; ++rank) {
        for (int file = 0; file < 8; ++file) {
            const char piece = static_cast<char>(
                std::tolower(static_cast<unsigned char>(
                    position.piece_at(file, rank))));
            if (piece == 'n' || piece == 'b') {
                non_pawn_material += 3;
            } else if (piece == 'r') {
                non_pawn_material += 5;
            } else if (piece == 'q') {
                non_pawn_material += 9;
            }
        }
    }
    return non_pawn_material <= 20 ? "endgame" : "middlegame";
}

EvidenceKind corpus_evidence(const Ability ability) noexcept {
    switch (ability) {
        case Ability::beginner:
            return EvidenceKind::recognition;
        case Ability::developing:
            return EvidenceKind::execution;
        case Ability::strong:
            return EvidenceKind::calculation;
        case Ability::grandmaster:
            return EvidenceKind::transfer;
    }
    return EvidenceKind::execution;
}

unsigned corpus_time_limit(const Ability ability) noexcept {
    switch (ability) {
        case Ability::beginner:
            return 0;
        case Ability::developing:
            return 180;
        case Ability::strong:
            return 300;
        case Ability::grandmaster:
            return 600;
    }
    return 0;
}

bool near_best(const AnalysisScore& best, const AnalysisScore& candidate) {
    if (best.kind != candidate.kind) {
        return false;
    }
    if (best.kind == ScoreKind::centipawns) {
        return candidate.value >= best.value - 80;
    }
    if (best.kind == ScoreKind::mate) {
        if (best.value > 0 && candidate.value > 0) {
            return candidate.value <= best.value + 2;
        }
        return best.value == candidate.value;
    }
    return false;
}

std::vector<AnalysisLine> ordered_analysis(const CorpusPosition& record) {
    auto lines = record.analysis;
    std::sort(lines.begin(), lines.end(),
              [](const AnalysisLine& left, const AnalysisLine& right) {
                  return left.rank < right.rank;
              });
    return lines;
}

std::string analysis_explanation(
    const CorpusPosition& record,
    const std::vector<AnalysisLine>& analysis) {
    std::ostringstream output;
    output << "In the source game, "
           << (Position::from_fen(record.fen).side_to_move() == Colour::white
                   ? record.white
                   : record.black)
           << " played " << record.played_move << '.';
    if (!analysis.empty() && !analysis.front().moves.empty()) {
        const auto& line = analysis.front();
        output << " " << record.search.engine << ", using "
               << record.search.algorithm << ", completed depth "
               << line.depth << ", preferred " << line.moves.front()
               << " with " << line.score.text() << ". Principal variation:";
        for (const auto& move : line.moves) {
            output << ' ' << move;
        }
        output << ". Search visited " << record.search.nodes << " of "
               << record.search.node_limit << " permitted nodes";
        if (record.search.node_limit_reached) {
            output << " and stopped at the node limit";
        }
        output << '.';
    }
    output << " This combines reproducible engine measurement with a "
              "grandmaster-game observation.";
    return output.str();
}

}  // namespace

std::string Checkpoint::refutation_for(const std::string_view response) const {
    const auto found = response_refutations.find(lower_case(std::string(response)));
    return found == response_refutations.end() ? refutation : found->second;
}

void LessonStore::load_database(const std::filesystem::path& path) {
    lessons_.clear();
    const CorpusDatabase database = CorpusDatabase::load(path);
    lessons_.reserve(database.positions.size());
    for (const auto& record : database.positions) {
        const Position position = Position::from_fen(record.fen);
        const auto analysis = ordered_analysis(record);

        Lesson lesson;
        lesson.version = CorpusDatabase::format_version;
        lesson.revision = corpus_content_revision(
            record, database.source, database.licence, database.generator);
        lesson.author = record.white + " / " + record.black;
        lesson.reviewer = database.generator;
        if (!record.search.engine.empty()) {
            lesson.reviewer += "; " + record.search.engine;
        }
        lesson.id = record.id;
        lesson.title = record.white + " - " + record.black;
        lesson.subtitle = record.event + ", " + record.date + ", round " +
                          record.round + "; position observed " +
                          std::to_string(record.occurrences) +
                          (record.occurrences == 1 ? " time" : " times");
        lesson.source = database.source + "; " + record.game_url + "; " +
                        database.licence;
        lesson.pgn = record.game_url;
        lesson.ability = record.ability;
        lesson.mode = default_study_mode(record.ability);
        const std::string phase = corpus_phase(position, record.ply);
        lesson.topics = {"grandmaster-data", phase};
        lesson.fen = record.fen;

        Checkpoint checkpoint;
        checkpoint.id = "decision";
        checkpoint.skill = "corpus." + phase;
        checkpoint.evidence = corpus_evidence(record.ability);
        checkpoint.transfer = TransferDistance::far;
        checkpoint.kind = "move";
        checkpoint.ply = 0;
        const bool white_to_move = position.side_to_move() == Colour::white;
        checkpoint.prompt = "Find a strong move for " +
                            std::string(white_to_move ? "White" : "Black") +
                            " in " + lesson.title + '.';
        checkpoint.context =
            "This position was mined from the configured game corpus. The "
            "database records its source, licence, exemplar game, observed "
            "continuations, and frozen search; the move evidence remains "
            "hidden until commitment.";

        if (!analysis.empty()) {
            const auto& best = analysis.front().score;
            for (const auto& line : analysis) {
                if (!line.moves.empty() && near_best(best, line.score) &&
                    std::find(checkpoint.accepted.begin(),
                              checkpoint.accepted.end(),
                              line.moves.front()) == checkpoint.accepted.end()) {
                    checkpoint.accepted.push_back(line.moves.front());
                }
            }
        }
        if (checkpoint.accepted.empty()) {
            throw std::runtime_error(
                "corpus position has no accepted frozen analysis root");
        }

        const std::string source_square = record.played_move.substr(0, 2);
        checkpoint.hints = {
            "There are " + std::to_string(position.legal_moves().size()) +
                " legal moves. Examine checks, captures, and forcing threats first.",
            "The source grandmaster moved the " +
                piece_name(position.piece_at(source_square)) + " from " +
                source_square + "."};
        checkpoint.refutation =
            "That move is legal, but the frozen native search does not retain "
            "it among this position's strongest measured continuations.";
        checkpoint.explanation = analysis_explanation(record, analysis);
        checkpoint.principle =
            "Compare reproducible native calculation with the grandmaster "
            "continuation instead of memorising a scripted maxim.";
        checkpoint.time_limit_seconds = corpus_time_limit(record.ability);
        checkpoint.engine_depth = std::max(1, analysis.front().depth);
        lesson.checkpoints.push_back(std::move(checkpoint));
        lessons_.push_back(std::move(lesson));
    }
    if (lessons_.empty()) {
        throw std::runtime_error(
            "corpus database contains no decision positions");
    }
}

const Lesson* LessonStore::find(const std::string_view id) const {
    const auto lesson = std::find_if(
        lessons_.begin(), lessons_.end(), [id](const Lesson& candidate) {
            return candidate.id == id;
        });
    return lesson == lessons_.end() ? nullptr : &*lesson;
}

const Lesson* LessonStore::last_imported_game() const noexcept {
    const auto lesson = std::find_if(
        lessons_.rbegin(), lessons_.rend(),
        [](const Lesson& candidate) { return !candidate.pgn.empty(); });
    return lesson == lessons_.rend() ? nullptr : &*lesson;
}

const std::vector<Lesson>& LessonStore::all() const noexcept {
    return lessons_;
}

std::vector<const Lesson*> LessonStore::matching(
    const std::optional<Ability> ability,
    const std::optional<StudyMode> mode,
    const std::string_view topic) const {
    std::vector<const Lesson*> result;
    for (const auto& lesson : lessons_) {
        if (ability.has_value() &&
            ability_rank(lesson.ability) > ability_rank(*ability)) {
            continue;
        }
        if (mode.has_value() && lesson.mode != *mode) {
            continue;
        }
        if (!topic.empty() && lesson.id != topic &&
            std::find(lesson.topics.begin(), lesson.topics.end(), topic) ==
                lesson.topics.end()) {
            continue;
        }
        result.push_back(&lesson);
    }
    return result;
}

const Lesson* LessonStore::best_matching(
    const Ability maximum_ability,
    const std::optional<StudyMode> mode,
    const std::string_view topic) const noexcept {
    const Lesson* best = nullptr;
    for (const auto& lesson : lessons_) {
        if (ability_rank(lesson.ability) > ability_rank(maximum_ability) ||
            (mode.has_value() && lesson.mode != *mode) ||
            (!topic.empty() && lesson.id != topic &&
             std::find(lesson.topics.begin(), lesson.topics.end(), topic) ==
                 lesson.topics.end())) {
            continue;
        }
        if (best == nullptr ||
            ability_rank(lesson.ability) > ability_rank(best->ability)) {
            best = &lesson;
        }
    }
    return best;
}

}  // namespace rook
