#include "rook/corpus.hpp"

#include "rook/game.hpp"
#include "rook/position.hpp"
#include "rook/text.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <istream>
#include <limits>
#include <map>
#include <ostream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace rook {

namespace {

constexpr std::size_t maximum_database_size = 64U * 1'024U * 1'024U;
constexpr std::size_t maximum_database_line = 1U * 1'024U * 1'024U;
constexpr std::size_t maximum_game_size = 8U * 1'024U * 1'024U;
constexpr std::size_t maximum_field_size = 256U * 1'024U;
constexpr std::size_t maximum_provenance_field_size = 4U * 1'024U;
constexpr std::size_t maximum_retained_corpus_size = 32U * 1'024U * 1'024U;
constexpr std::size_t maximum_database_positions = 100'000;
constexpr std::size_t maximum_analysis_lines = 32;
constexpr std::size_t maximum_pv_moves = 256;

class LineTooLong final : public std::runtime_error {
  public:
    LineTooLong() : std::runtime_error("input line exceeds its size limit") {}
};

class BoundedLineReader final {
  public:
    BoundedLineReader(std::istream& input, const std::size_t maximum)
        : input_(input), buffer_(maximum + 2U), maximum_(maximum) {}

    [[nodiscard]] bool next(std::string& line) {
        input_.getline(buffer_.data(),
                       static_cast<std::streamsize>(buffer_.size()), '\n');
        const auto count = input_.gcount();
        if (input_.bad()) {
            throw std::runtime_error("cannot read bounded input line");
        }
        if (input_.fail() && !input_.eof()) {
            input_.clear();
            for (char ignored = '\0'; input_.get(ignored);) {
                if (ignored == '\n') {
                    break;
                }
            }
            if (input_.bad()) {
                throw std::runtime_error(
                    "cannot discard oversized input line");
            }
            throw LineTooLong{};
        }
        if (count == 0 && input_.eof()) {
            return false;
        }
        std::size_t stored = static_cast<std::size_t>(count);
        if (!input_.eof()) {
            --stored;
        }
        if (stored > maximum_) {
            throw LineTooLong{};
        }
        line.assign(buffer_.data(), stored);
        return true;
    }

  private:
    std::istream& input_;
    std::vector<char> buffer_;
    std::size_t maximum_ = 0;
};

bool starts_with_event_tag(const std::string_view line) noexcept {
    return line.starts_with("[Event ");
}

bool is_blank(const std::string_view line) noexcept {
    return std::all_of(line.begin(), line.end(), [](const char ch) {
        return std::isspace(static_cast<unsigned char>(ch)) != 0;
    });
}

bool has_ascii_control(const std::string_view value) noexcept {
    return std::any_of(value.begin(), value.end(), [](const char raw) {
        const auto byte = static_cast<unsigned char>(raw);
        return byte < 0x20U || byte == 0x7fU;
    });
}

void validate_retained_tag(const std::string_view value,
                           const std::string_view name) {
    if (value.size() > maximum_provenance_field_size) {
        throw std::runtime_error("PGN " + std::string(name) +
                                 " exceeds 4 KiB retained-provenance limit");
    }
    if (has_ascii_control(value) || has_unsafe_utf8(value)) {
        throw std::runtime_error("PGN " + std::string(name) +
                                 " contains invalid or unsafe text");
    }
}

std::string retained_tag_or(const Game& game,
                            const std::string_view name,
                            const std::string_view fallback = {}) {
    const auto tag = game.tag(name);
    const std::string_view value = tag.has_value() ? *tag : fallback;
    validate_retained_tag(value, name);
    return std::string(value);
}

struct RetainedGameMetadata final {
    std::string white;
    std::string black;
    int white_rating = 0;
    int black_rating = 0;
    std::string event;
    std::string date;
    std::string round;
    std::string game_url;
};

int parse_rating(const Game& game, const std::string_view name) noexcept {
    const auto text = game.tag(name);
    if (!text.has_value()) {
        return 0;
    }
    int value = 0;
    const auto result =
        std::from_chars(text->data(), text->data() + text->size(), value);
    if (result.ec != std::errc{} || result.ptr != text->data() + text->size() ||
        value < 0 || value > 4'000) {
        return 0;
    }
    return value;
}

RetainedGameMetadata retained_metadata(const Game& game) {
    RetainedGameMetadata result;
    result.white = retained_tag_or(game, "White", "?");
    result.black = retained_tag_or(game, "Black", "?");
    result.white_rating = parse_rating(game, "WhiteElo");
    result.black_rating = parse_rating(game, "BlackElo");
    result.event = retained_tag_or(game, "Event", "Unknown event");
    result.date = retained_tag_or(game, "Date", "????.??.??");
    result.round = retained_tag_or(game, "Round", "?");
    result.game_url = retained_tag_or(game, "GameURL");
    return result;
}

std::size_t retained_position_size(const CorpusPosition& record,
                                   const std::string_view position_key) {
    constexpr std::size_t allocation_overhead = 256U;
    return sizeof(CorpusPosition) + sizeof(CorpusMove) + allocation_overhead +
           position_key.size() + record.id.size() + record.fen.size() +
           record.played_move.size() + record.white.size() +
           record.black.size() + record.event.size() + record.date.size() +
           record.round.size() + record.game_url.size() +
           record.continuations.front().uci.size();
}

std::size_t retained_continuation_size(const std::string_view move) {
    constexpr std::size_t allocation_overhead = 64U;
    return sizeof(CorpusMove) + allocation_overhead + move.size();
}

bool is_gm(const Game& game, const std::string_view name) {
    const auto value = game.tag(name);
    return value.has_value() && *value == "GM";
}

bool is_standard_game(const Game& game) {
    const auto variant = game.tag("Variant");
    return !variant.has_value() || *variant == "Standard" ||
           *variant == "Chess";
}

bool eligible_game(const Game& game, const CorpusMiningOptions& options) {
    if (!is_standard_game(game)) {
        return false;
    }
    const int white = parse_rating(game, "WhiteElo");
    const int black = parse_rating(game, "BlackElo");
    const bool ratings = white >= options.minimum_rating &&
                         black >= options.minimum_rating;
    const bool titles = options.accept_gm_titles &&
                        is_gm(game, "WhiteTitle") &&
                        is_gm(game, "BlackTitle");
    return ratings || titles;
}

std::string encode(const std::string_view value) {
    if (value.size() > maximum_field_size) {
        throw std::runtime_error("corpus field exceeds 256 KiB limit");
    }
    if (has_ascii_control(value) || has_unsafe_utf8(value)) {
        throw std::runtime_error(
            "corpus field contains invalid UTF-8 or a control byte");
    }
    constexpr char digits[] = "0123456789ABCDEF";
    std::string result;
    result.reserve(value.size());
    for (const char raw : value) {
        const auto byte = static_cast<unsigned char>(raw);
        if ((byte >= 'a' && byte <= 'z') ||
            (byte >= 'A' && byte <= 'Z') ||
            (byte >= '0' && byte <= '9') || byte == '-' || byte == '_' ||
            byte == '.' || byte == '~') {
            result.push_back(static_cast<char>(byte));
        } else {
            result.push_back('%');
            result.push_back(digits[(byte >> 4U) & 0x0fU]);
            result.push_back(digits[byte & 0x0fU]);
        }
    }
    return result;
}

int hex_digit(const char ch) noexcept {
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'A' && ch <= 'F') {
        return ch - 'A' + 10;
    }
    if (ch >= 'a' && ch <= 'f') {
        return ch - 'a' + 10;
    }
    return -1;
}

std::string decode(const std::string_view value) {
    if (value.size() > maximum_field_size * 3U) {
        throw std::runtime_error("encoded corpus field is too large");
    }
    std::string result;
    result.reserve(value.size());
    for (std::size_t index = 0; index < value.size(); ++index) {
        if (value[index] != '%') {
            const auto byte = static_cast<unsigned char>(value[index]);
            if (byte < 0x20U || byte == 0x7fU || value[index] == '\t') {
                throw std::runtime_error("corpus field contains a control byte");
            }
            result.push_back(value[index]);
            continue;
        }
        if (index + 2 >= value.size()) {
            throw std::runtime_error("truncated corpus field escape");
        }
        const int high = hex_digit(value[index + 1]);
        const int low = hex_digit(value[index + 2]);
        if (high < 0 || low < 0) {
            throw std::runtime_error("invalid corpus field escape");
        }
        const auto byte = static_cast<unsigned char>((high << 4) | low);
        if (byte < 0x20U || byte == 0x7fU) {
            throw std::runtime_error("decoded corpus field contains a control byte");
        }
        result.push_back(static_cast<char>(byte));
        index += 2;
    }
    if (result.size() > maximum_field_size) {
        throw std::runtime_error("decoded corpus field exceeds 256 KiB limit");
    }
    if (has_ascii_control(result) || has_unsafe_utf8(result)) {
        throw std::runtime_error(
            "decoded corpus field contains invalid UTF-8 or a control byte");
    }
    return result;
}

std::vector<std::string_view> fields(const std::string_view line) {
    std::vector<std::string_view> result;
    std::size_t start = 0;
    while (start <= line.size()) {
        const auto tab = line.find('\t', start);
        result.push_back(line.substr(
            start, tab == std::string_view::npos ? std::string_view::npos
                                                  : tab - start));
        if (result.size() > 16U) {
            throw std::runtime_error("corpus record has too many fields");
        }
        if (tab == std::string_view::npos) {
            break;
        }
        start = tab + 1;
    }
    return result;
}

template <typename Integer>
Integer integer(const std::string_view text, const std::string_view field_name) {
    Integer value{};
    const auto result =
        std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size()) {
        throw std::runtime_error("invalid corpus " + std::string(field_name));
    }
    return value;
}

std::string score_kind_text(const ScoreKind kind) {
    switch (kind) {
        case ScoreKind::unknown:
            return "unknown";
        case ScoreKind::centipawns:
            return "cp";
        case ScoreKind::mate:
            return "mate";
    }
    return "unknown";
}

ScoreKind parse_score_kind(const std::string_view value) {
    if (value == "unknown") {
        return ScoreKind::unknown;
    }
    if (value == "cp") {
        return ScoreKind::centipawns;
    }
    if (value == "mate") {
        return ScoreKind::mate;
    }
    throw std::runtime_error("unknown corpus analysis score kind");
}

std::int64_t score_preference(const AnalysisScore& score) noexcept {
    constexpr std::int64_t mate_boundary = 1'000'000;
    if (score.kind == ScoreKind::mate) {
        if (score.value > 0) {
            return mate_boundary - score.value;
        }
        return -mate_boundary - score.value;
    }
    return score.value;
}

void validate_uci(const Position& position, const std::string_view move) {
    static_cast<void>(position.parse_uci(move));
}

std::string corpus_position_key(const Position& position) {
    return repetition_key(position) + "|halfmove=" +
           std::to_string(position.halfmove_clock());
}

void validate_position(CorpusPosition& record) {
    if (record.id.empty() || record.id.size() > 64 ||
        !std::all_of(record.id.begin(), record.id.end(), [](const char ch) {
            return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
                   ch == '-';
        })) {
        throw std::runtime_error("invalid corpus position identifier");
    }
    const Position position = Position::from_fen(record.fen);
    validate_uci(position, record.played_move);
    if (record.white_rating < 0 || record.white_rating > 4'000 ||
        record.black_rating < 0 || record.black_rating > 4'000 ||
        record.ply > 1'000'000U) {
        throw std::runtime_error("corpus position metadata is out of range");
    }
    if (record.occurrences == 0 || record.continuations.empty()) {
        throw std::runtime_error("corpus position has no observations");
    }
    if (record.continuations.size() > 256 ||
        record.analysis.size() > maximum_analysis_lines) {
        throw std::runtime_error("corpus position has too many lines");
    }
    std::vector<std::string> seen;
    std::uint64_t continuation_total = 0;
    bool observed_played_move = false;
    for (const auto& continuation : record.continuations) {
        validate_uci(position, continuation.uci);
        if (continuation.count == 0 ||
            std::find(seen.begin(), seen.end(), continuation.uci) != seen.end()) {
            throw std::runtime_error("invalid corpus continuation frequency");
        }
        seen.push_back(continuation.uci);
        observed_played_move = observed_played_move ||
                               continuation.uci == record.played_move;
        if (continuation.count >
            std::numeric_limits<std::uint64_t>::max() - continuation_total) {
            throw std::runtime_error("corpus continuation count overflows");
        }
        continuation_total += continuation.count;
    }
    if (!observed_played_move || continuation_total != record.occurrences) {
        throw std::runtime_error(
            "corpus observations disagree with continuation frequencies");
    }
    if (record.analysis.empty()) {
        throw std::runtime_error("corpus position has no frozen analysis");
    }
    if (record.search.engine.empty() || record.search.algorithm.empty() ||
        record.search.requested_depth < 1 ||
        record.search.requested_depth > 32 ||
        record.search.completed_depth < 0 ||
        record.search.completed_depth > record.search.requested_depth ||
        record.search.multi_pv < 1 || record.search.multi_pv > 32 ||
        record.analysis.size() >
            static_cast<std::size_t>(record.search.multi_pv) ||
        record.search.node_limit < 1 ||
        record.search.node_limit > 100'000'000U ||
        record.search.nodes < 1 ||
        record.search.nodes > record.search.node_limit ||
        (record.search.node_limit_reached &&
         (record.search.nodes != record.search.node_limit ||
          record.search.completed_depth >= record.search.requested_depth)) ||
        (!record.search.node_limit_reached &&
         record.search.completed_depth != record.search.requested_depth)) {
        throw std::runtime_error("invalid corpus search provenance");
    }

    std::set<int> ranks;
    std::map<int, std::int64_t> scores_by_rank;
    std::set<std::string> roots;
    for (const auto& line : record.analysis) {
        if (line.rank < 1 || line.rank > static_cast<int>(maximum_analysis_lines) ||
            line.depth < 0 || line.depth > 128 || line.moves.empty() ||
            line.moves.size() > maximum_pv_moves ||
            line.depth != record.search.completed_depth ||
            line.score.kind == ScoreKind::unknown ||
            (line.score.kind == ScoreKind::centipawns &&
             (line.score.value < -30'000 || line.score.value > 30'000)) ||
            (line.score.kind == ScoreKind::mate &&
             (line.score.value < -128 || line.score.value > 128)) ||
            !ranks.insert(line.rank).second ||
            !roots.insert(line.moves.front()).second) {
            throw std::runtime_error("invalid corpus analysis line");
        }
        scores_by_rank.emplace(line.rank, score_preference(line.score));
        Position cursor = position;
        for (const auto& move : line.moves) {
            cursor = cursor.play_uci(move);
        }
    }
    for (int rank = 1; rank <= static_cast<int>(ranks.size()); ++rank) {
        if (!ranks.contains(rank)) {
            throw std::runtime_error("corpus analysis ranks are not contiguous");
        }
        if (rank > 1 && scores_by_rank.at(rank) >
                            scores_by_rank.at(rank - 1)) {
            throw std::runtime_error(
                "corpus analysis scores contradict their ranks");
        }
    }
}

std::string continuations_text(std::vector<CorpusMove> continuations) {
    std::sort(continuations.begin(), continuations.end(),
              [](const CorpusMove& left, const CorpusMove& right) {
                  if (left.count != right.count) {
                      return left.count > right.count;
                  }
                  return left.uci < right.uci;
              });
    std::ostringstream output;
    bool first = true;
    for (const auto& item : continuations) {
        if (!first) {
            output << ',';
        }
        first = false;
        output << item.uci << ':' << item.count;
    }
    return output.str();
}

std::vector<CorpusMove> parse_continuations(const std::string_view text) {
    std::vector<CorpusMove> result;
    std::size_t start = 0;
    while (start < text.size()) {
        const auto comma = text.find(',', start);
        const auto item = text.substr(
            start, comma == std::string_view::npos ? std::string_view::npos
                                                    : comma - start);
        const auto colon = item.find(':');
        if (colon == std::string_view::npos) {
            throw std::runtime_error("invalid corpus continuation list");
        }
        CorpusMove move;
        move.uci = std::string(item.substr(0, colon));
        move.count = integer<std::uint64_t>(item.substr(colon + 1),
                                            "continuation count");
        if (result.size() >= 256U) {
            throw std::runtime_error("too many corpus continuations");
        }
        result.push_back(std::move(move));
        if (comma == std::string_view::npos) {
            break;
        }
        start = comma + 1;
    }
    return result;
}

std::string pv_text(const std::vector<std::string>& moves) {
    std::ostringstream output;
    for (std::size_t index = 0; index < moves.size(); ++index) {
        if (index != 0) {
            output << ' ';
        }
        output << moves[index];
    }
    return output.str();
}

std::vector<std::string> parse_pv(const std::string_view value) {
    std::istringstream input{std::string(value)};
    std::vector<std::string> result;
    for (std::string move; input >> move;) {
        if (result.size() >= maximum_pv_moves) {
            throw std::runtime_error("corpus principal variation is too long");
        }
        result.push_back(std::move(move));
    }
    return result;
}

void append_database_line(std::string& payload, std::string line) {
    if (line.size() > maximum_database_line ||
        payload.size() > maximum_database_size - line.size() - 1U) {
        throw std::runtime_error("encoded corpus database exceeds its size limit");
    }
    payload += line;
    payload.push_back('\n');
}

Ability ability_from_complexity(const Position& position,
                                const std::size_t ply) {
    const auto choices = position.legal_moves().size();
    if (ply < 20) {
        return Ability::beginner;
    }
    if (ply < 36 || choices <= 24) {
        return Ability::developing;
    }
    if (choices <= 36) {
        return Ability::strong;
    }
    return Ability::grandmaster;
}

}  // namespace

std::string corpus_position_id(const std::string_view position_key) {
    std::uint64_t hash = 14'695'981'039'346'656'037ULL;
    for (const char raw : position_key) {
        hash ^= static_cast<unsigned char>(raw);
        hash *= 1'099'511'628'211ULL;
    }
    std::ostringstream output;
    output << "gm-" << std::hex << std::setfill('0') << std::setw(16) << hash;
    return output.str();
}

std::string corpus_content_revision(const CorpusPosition& position,
                                    const std::string_view source,
                                    const std::string_view licence,
                                    const std::string_view generator) {
    std::uint64_t hash = 14'695'981'039'346'656'037ULL;
    const auto add = [&](const std::string_view value) {
        const std::string length = std::to_string(value.size());
        for (const char raw : length) {
            hash ^= static_cast<unsigned char>(raw);
            hash *= 1'099'511'628'211ULL;
        }
        hash ^= static_cast<unsigned char>(':');
        hash *= 1'099'511'628'211ULL;
        for (const char raw : value) {
            hash ^= static_cast<unsigned char>(raw);
            hash *= 1'099'511'628'211ULL;
        }
    };
    const auto add_integer = [&](const auto value) {
        add(std::to_string(value));
    };

    add("rookdb-v1");
    add(source);
    add(licence);
    add(generator);
    add(position.id);
    add(position.fen);
    add(position.played_move);
    add(position.white);
    add(position.black);
    add_integer(position.white_rating);
    add_integer(position.black_rating);
    add(position.event);
    add(position.date);
    add(position.round);
    add(position.game_url);
    add_integer(position.ply);
    add_integer(position.occurrences);
    add(ability_name(position.ability));
    add(continuations_text(position.continuations));
    add(position.search.engine);
    add(position.search.algorithm);
    add_integer(position.search.requested_depth);
    add_integer(position.search.completed_depth);
    add_integer(position.search.multi_pv);
    add_integer(position.search.nodes);
    add_integer(position.search.node_limit);
    add(position.search.node_limit_reached ? "node-limit" : "complete");

    auto analysis = position.analysis;
    std::sort(analysis.begin(), analysis.end(),
              [](const AnalysisLine& left, const AnalysisLine& right) {
                  return left.rank < right.rank;
              });
    for (const auto& line : analysis) {
        add_integer(line.rank);
        add_integer(line.depth);
        add(score_kind_text(line.score.kind));
        add_integer(line.score.value);
        add(pv_text(line.moves));
    }

    std::ostringstream output;
    output << "rookdb-v1-" << std::hex << std::setfill('0') << std::setw(16)
           << hash;
    return output.str();
}

void CorpusDatabase::write(std::ostream& output) const {
    if (source.empty() || licence.empty() || generator.empty() ||
        positions.empty() || positions.size() > maximum_database_positions) {
        throw std::runtime_error("corpus database is incomplete or too large");
    }
    std::set<std::string> ids;
    std::set<std::string> position_keys;
    for (auto record : positions) {
        validate_position(record);
        if (!ids.insert(record.id).second ||
            !position_keys.insert(
                corpus_position_key(Position::from_fen(record.fen))).second) {
            throw std::runtime_error("corpus database contains duplicates");
        }
    }
    std::string payload;
    payload.reserve(std::min(maximum_database_size,
                             positions.size() * 1'024U));
    append_database_line(payload,
                         "rookdb\t" + std::to_string(format_version));
    append_database_line(payload, "meta\tsource\t" + encode(source));
    append_database_line(payload, "meta\tlicence\t" + encode(licence));
    append_database_line(payload, "meta\tgenerator\t" + encode(generator));
    for (auto record : positions) {
        std::ostringstream record_line;
        record_line << "position\t" << encode(record.id) << '\t'
             << encode(record.fen) << '\t' << encode(record.played_move)
             << '\t' << encode(record.white) << '\t' << encode(record.black)
             << '\t' << record.white_rating << '\t' << record.black_rating
             << '\t' << encode(record.event) << '\t' << encode(record.date)
             << '\t' << encode(record.round) << '\t'
             << encode(record.game_url) << '\t' << record.ply << '\t'
             << record.occurrences << '\t' << ability_name(record.ability)
             << '\t' << continuations_text(record.continuations);
        append_database_line(payload, record_line.str());
        if (!record.analysis.empty()) {
            record_line.str(std::string{});
            record_line.clear();
            record_line << "search\t" << encode(record.id) << '\t'
                 << encode(record.search.engine) << '\t'
                 << encode(record.search.algorithm) << '\t'
                 << record.search.requested_depth << '\t'
                 << record.search.completed_depth << '\t'
                 << record.search.multi_pv << '\t' << record.search.nodes
                 << '\t' << record.search.node_limit << '\t'
                 << (record.search.node_limit_reached ? "node-limit"
                                                      : "complete");
            append_database_line(payload, record_line.str());
        }
        std::sort(record.analysis.begin(), record.analysis.end(),
                  [](const AnalysisLine& left, const AnalysisLine& right) {
                      return left.rank < right.rank;
                  });
        for (const auto& analysis_line : record.analysis) {
            std::ostringstream encoded_line;
            encoded_line << "analysis\t" << encode(record.id) << '\t'
                         << analysis_line.rank << '\t' << analysis_line.depth
                         << '\t' << score_kind_text(analysis_line.score.kind)
                         << '\t' << analysis_line.score.value << '\t'
                         << encode(pv_text(analysis_line.moves));
            append_database_line(payload, encoded_line.str());
        }
    }
    output.write(payload.data(), static_cast<std::streamsize>(payload.size()));
    if (!output) {
        throw std::runtime_error("cannot finish corpus database output");
    }
}

CorpusDatabase CorpusDatabase::read(std::istream& input) {
    CorpusDatabase database;
    database.generator.clear();
    std::map<std::string, std::size_t> indices;
    std::string line;
    std::size_t line_number = 0;
    std::size_t total = 0;
    bool header = false;
    bool source_metadata = false;
    bool licence_metadata = false;
    bool generator_metadata = false;
    BoundedLineReader lines{input, maximum_database_line};
    while (lines.next(line)) {
        ++line_number;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        total += line.size() + 1;
        if (total > maximum_database_size) {
            throw std::runtime_error("corpus database exceeds its size limit");
        }
        try {
            const auto parts = fields(line);
            if (!header) {
                if (parts.size() != 2 || parts[0] != "rookdb" ||
                    integer<unsigned>(parts[1], "version") != format_version) {
                    throw std::runtime_error("unsupported corpus database header");
                }
                header = true;
                continue;
            }
            if (parts.empty() || parts[0].empty()) {
                throw std::runtime_error("empty corpus database record");
            }
            if (parts[0] == "meta") {
                if (parts.size() != 3) {
                    throw std::runtime_error("invalid corpus metadata record");
                }
                const auto value = decode(parts[2]);
                if (parts[1] == "source") {
                    if (source_metadata) {
                        throw std::runtime_error("duplicate corpus source metadata");
                    }
                    source_metadata = true;
                    database.source = value;
                } else if (parts[1] == "licence") {
                    if (licence_metadata) {
                        throw std::runtime_error("duplicate corpus licence metadata");
                    }
                    licence_metadata = true;
                    database.licence = value;
                } else if (parts[1] == "generator") {
                    if (generator_metadata) {
                        throw std::runtime_error("duplicate corpus generator metadata");
                    }
                    generator_metadata = true;
                    database.generator = value;
                } else {
                    throw std::runtime_error("unknown corpus metadata field");
                }
                continue;
            }
            if (parts[0] == "position") {
                if (parts.size() != 16 ||
                    database.positions.size() >= maximum_database_positions) {
                    throw std::runtime_error("invalid corpus position record");
                }
                CorpusPosition record;
                record.id = decode(parts[1]);
                record.fen = decode(parts[2]);
                record.played_move = decode(parts[3]);
                record.white = decode(parts[4]);
                record.black = decode(parts[5]);
                record.white_rating = integer<int>(parts[6], "white rating");
                record.black_rating = integer<int>(parts[7], "black rating");
                record.event = decode(parts[8]);
                record.date = decode(parts[9]);
                record.round = decode(parts[10]);
                record.game_url = decode(parts[11]);
                record.ply = integer<std::size_t>(parts[12], "ply");
                record.occurrences =
                    integer<std::uint64_t>(parts[13], "occurrences");
                const auto parsed_ability = parse_ability(parts[14]);
                if (!parsed_ability.has_value()) {
                    throw std::runtime_error("invalid corpus ability");
                }
                record.ability = *parsed_ability;
                record.continuations = parse_continuations(parts[15]);
                if (!indices.emplace(record.id, database.positions.size()).second) {
                    throw std::runtime_error("duplicate corpus position identifier");
                }
                database.positions.push_back(std::move(record));
                continue;
            }
            if (parts[0] == "analysis") {
                if (parts.size() != 7) {
                    throw std::runtime_error("invalid corpus analysis record");
                }
                const auto id = decode(parts[1]);
                const auto found = indices.find(id);
                if (found == indices.end()) {
                    throw std::runtime_error("analysis precedes its corpus position");
                }
                auto& position = database.positions[found->second];
                if (position.search.engine.empty()) {
                    throw std::runtime_error("analysis precedes search provenance");
                }
                if (position.analysis.size() >= maximum_analysis_lines) {
                    throw std::runtime_error("too many corpus analysis records");
                }
                AnalysisLine analysis;
                analysis.rank = integer<int>(parts[2], "analysis rank");
                analysis.depth = integer<int>(parts[3], "analysis depth");
                analysis.score.kind = parse_score_kind(parts[4]);
                analysis.score.value = integer<int>(parts[5], "analysis score");
                analysis.moves = parse_pv(decode(parts[6]));
                position.analysis.push_back(std::move(analysis));
                continue;
            }
            if (parts[0] == "search") {
                if (parts.size() != 10) {
                    throw std::runtime_error("invalid corpus search record");
                }
                const auto id = decode(parts[1]);
                const auto found = indices.find(id);
                if (found == indices.end()) {
                    throw std::runtime_error("search precedes its corpus position");
                }
                auto& search = database.positions[found->second].search;
                if (!search.engine.empty()) {
                    throw std::runtime_error("duplicate corpus search record");
                }
                search.engine = decode(parts[2]);
                search.algorithm = decode(parts[3]);
                search.requested_depth =
                    integer<int>(parts[4], "requested depth");
                search.completed_depth =
                    integer<int>(parts[5], "completed depth");
                search.multi_pv = integer<int>(parts[6], "multi pv");
                search.nodes = integer<std::uint64_t>(parts[7], "search nodes");
                search.node_limit =
                    integer<std::uint64_t>(parts[8], "search node limit");
                if (parts[9] == "node-limit") {
                    search.node_limit_reached = true;
                } else if (parts[9] != "complete") {
                    throw std::runtime_error("invalid corpus search status");
                }
                continue;
            }
            throw std::runtime_error("unknown corpus database record");
        } catch (const std::exception& error) {
            throw std::runtime_error("corpus database line " +
                                     std::to_string(line_number) + ": " +
                                     error.what());
        }
    }
    if (!header || !source_metadata || !licence_metadata ||
        !generator_metadata || database.source.empty() ||
        database.licence.empty() || database.generator.empty() ||
        database.positions.empty()) {
        throw std::runtime_error("corpus database is incomplete");
    }
    std::set<std::string> position_keys;
    for (auto& record : database.positions) {
        validate_position(record);
        if (!position_keys.insert(
                corpus_position_key(Position::from_fen(record.fen))).second) {
            throw std::runtime_error("duplicate corpus chess position");
        }
    }
    return database;
}

CorpusDatabase CorpusDatabase::load(const std::filesystem::path& path) {
    const auto status = std::filesystem::symlink_status(path);
    if (std::filesystem::is_symlink(status) ||
        !std::filesystem::is_regular_file(status)) {
        throw std::runtime_error("corpus database is not a plain regular file: " +
                                 path.string());
    }
    if (std::filesystem::file_size(path) > maximum_database_size) {
        throw std::runtime_error("corpus database exceeds 64 MiB limit");
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("cannot open corpus database: " + path.string());
    }
    return read(input);
}

PgnCorpusMiner::PgnCorpusMiner(CorpusMiningOptions options)
    : options_(std::move(options)) {
    if (options_.minimum_rating < 0 || options_.minimum_rating > 4'000 ||
        options_.minimum_ply >= options_.maximum_ply || options_.stride == 0 ||
        options_.maximum_positions == 0 ||
        options_.maximum_positions > maximum_database_positions ||
        options_.source.empty() || options_.licence.empty()) {
        throw std::invalid_argument("invalid corpus mining options");
    }
}

CorpusMiningStats PgnCorpusMiner::mine(std::istream& input,
                                       CorpusDiagnostic diagnostic) {
    CorpusMiningStats stats;
    std::map<std::string, std::size_t> positions_by_key;
    for (std::size_t index = 0; index < positions_.size(); ++index) {
        positions_by_key.emplace(corpus_position_key(
                                     Position::from_fen(positions_[index].fen)),
                                 index);
    }

    const auto process = [&](const std::string_view text) {
        if (text.empty()) {
            return;
        }
        ++stats.games_seen;
        try {
            const Game game = Game::from_pgn(text);
            if (!eligible_game(game, options_)) {
                ++stats.games_filtered;
                return;
            }
            const RetainedGameMetadata metadata = retained_metadata(game);
            ++stats.games_accepted;
            const auto& plies = game.main_line().plies();
            const auto& history = game.position_history();
            const std::size_t last =
                std::min(options_.maximum_ply, plies.size());
            for (std::size_t ply = options_.minimum_ply; ply < last;
                 ply += options_.stride) {
                ++stats.positions_seen;
                const Position& position = history[ply];
                const std::string key = corpus_position_key(position);
                const std::string move = plies[ply].move.uci();
                const auto found = positions_by_key.find(key);
                if (found != positions_by_key.end()) {
                    auto& record = positions_[found->second];
                    const auto continuation = std::find_if(
                        record.continuations.begin(), record.continuations.end(),
                        [&](const CorpusMove& item) { return item.uci == move; });
                    if (continuation == record.continuations.end()) {
                        const std::size_t added =
                            retained_continuation_size(move);
                        if (added > maximum_retained_corpus_size -
                                        retained_bytes_) {
                            continue;
                        }
                        record.continuations.push_back({move, 1});
                        retained_bytes_ += added;
                    } else {
                        if (continuation->count ==
                            std::numeric_limits<std::uint64_t>::max()) {
                            throw std::runtime_error(
                                "corpus continuation count overflows");
                        }
                        ++continuation->count;
                    }
                    if (record.occurrences ==
                        std::numeric_limits<std::uint64_t>::max()) {
                        throw std::runtime_error(
                            "corpus occurrence count overflows");
                    }
                    ++record.occurrences;
                    continue;
                }
                if (positions_.size() >= options_.maximum_positions) {
                    continue;
                }
                CorpusPosition record;
                record.id = corpus_position_id(key);
                record.fen = position.fen();
                record.played_move = move;
                record.white = metadata.white;
                record.black = metadata.black;
                record.white_rating = metadata.white_rating;
                record.black_rating = metadata.black_rating;
                record.event = metadata.event;
                record.date = metadata.date;
                record.round = metadata.round;
                record.game_url = metadata.game_url;
                record.ply = ply;
                record.occurrences = 1;
                record.ability = ability_from_complexity(position, ply);
                record.continuations.push_back({move, 1});
                const std::size_t added = retained_position_size(record, key);
                if (added > maximum_retained_corpus_size - retained_bytes_) {
                    continue;
                }
                const auto inserted =
                    positions_by_key.emplace(key, positions_.size());
                if (!inserted.second) {
                    throw std::runtime_error(
                        "duplicate retained corpus position key");
                }
                try {
                    positions_.push_back(std::move(record));
                } catch (...) {
                    positions_by_key.erase(inserted.first);
                    throw;
                }
                retained_bytes_ += added;
            }
        } catch (const std::exception& error) {
            ++stats.games_rejected;
            if (diagnostic) {
                diagnostic(stats.games_seen, error.what());
            }
        }
    };

    std::string game_text;
    bool quarantined = false;
    std::string line;
    BoundedLineReader lines{input, maximum_database_line};
    while (true) {
        try {
            if (!lines.next(line)) {
                break;
            }
        } catch (const LineTooLong&) {
            if (!quarantined) {
                ++stats.games_seen;
                ++stats.games_rejected;
                if (diagnostic) {
                    diagnostic(stats.games_seen,
                               "PGN game contains a line over 1 MiB");
                }
            }
            game_text.clear();
            quarantined = true;
            continue;
        }
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (starts_with_event_tag(line) &&
            (quarantined || !game_text.empty())) {
            if (!quarantined) {
                process(game_text);
            }
            if (options_.maximum_games != 0 &&
                stats.games_seen >= options_.maximum_games) {
                game_text.clear();
                break;
            }
            game_text.clear();
            quarantined = false;
        }
        if (quarantined) {
            continue;
        }
        if (game_text.empty() && is_blank(line)) {
            continue;
        }
        if (game_text.size() > maximum_game_size - line.size() - 1U) {
            ++stats.games_seen;
            ++stats.games_rejected;
            if (diagnostic) {
                diagnostic(stats.games_seen, "PGN game exceeds 8 MiB limit");
            }
            game_text.clear();
            quarantined = true;
            continue;
        }
        game_text += line;
        game_text.push_back('\n');
    }
    if (!quarantined && !game_text.empty() &&
        (options_.maximum_games == 0 ||
         stats.games_seen < options_.maximum_games)) {
        process(game_text);
    }
    stats.positions_retained = positions_.size();
    return stats;
}

CorpusDatabase PgnCorpusMiner::database() const {
    CorpusDatabase result;
    result.source = options_.source;
    result.licence = options_.licence;
    result.positions = positions_;
    return result;
}

}  // namespace rook
