#include "rook/game.hpp"

#include "rook/text.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <limits>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rook {

namespace {

constexpr unsigned maximum_nag = 255;
constexpr std::size_t maximum_pgn_size = 8U * 1024U * 1024U;
constexpr unsigned maximum_variation_depth = 64;

bool is_ascii_space(const char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' ||
           ch == '\f' || ch == '\v';
}

bool is_ascii_horizontal_space(const char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\f' || ch == '\v';
}

bool is_ascii_alpha(const char ch) noexcept {
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
}

bool is_ascii_digit(const char ch) noexcept {
    return ch >= '0' && ch <= '9';
}

bool valid_tag_name(const std::string_view name) noexcept {
    return !name.empty() && is_ascii_alpha(name.front()) &&
           std::all_of(name.begin(), name.end(), [](const char ch) {
               return is_ascii_alpha(ch) || is_ascii_digit(ch) || ch == '_';
           });
}

void validate_tag(const std::string_view name, const std::string_view value) {
    if (!valid_tag_name(name)) {
        throw std::invalid_argument(
            "PGN tag name must start with an ASCII letter and contain only "
            "ASCII letters, digits, or underscore");
    }
    if (value.find('\0') != std::string_view::npos ||
        value.find_first_of("\r\n") != std::string_view::npos) {
        throw std::invalid_argument("PGN tag value cannot contain NUL or a line break");
    }
}

void validate_comment(const PgnComment& comment) {
    if (comment.text.find('\0') != std::string::npos) {
        throw std::invalid_argument("PGN comment cannot contain NUL");
    }
    if (comment.style == PgnCommentStyle::brace &&
        comment.text.find('}') != std::string::npos) {
        throw std::invalid_argument("brace PGN comment cannot contain '}'");
    }
    if (comment.style == PgnCommentStyle::line &&
        comment.text.find_first_of("\r\n") != std::string::npos) {
        throw std::invalid_argument("line PGN comment cannot contain a line break");
    }
}

int square_index(const std::string_view square) {
    if (square.size() != 2 || square[0] < 'a' || square[0] > 'h' ||
        square[1] < '1' || square[1] > '8') {
        throw std::logic_error("position returned an invalid square");
    }
    return (square[1] - '1') * 8 + square[0] - 'a';
}

std::vector<std::string_view> fen_fields(const std::string& fen) {
    std::vector<std::string_view> fields;
    std::size_t begin = 0;
    while (begin <= fen.size()) {
        const auto separator = fen.find(' ', begin);
        fields.emplace_back(
            fen.data() + begin,
            separator == std::string::npos ? fen.size() - begin
                                           : separator - begin);
        if (separator == std::string::npos) {
            break;
        }
        begin = separator + 1;
    }
    if (fields.size() != 6) {
        throw std::logic_error("position returned malformed FEN");
    }
    return fields;
}

bool has_legal_en_passant_capture(const Position& position) {
    const auto square = position.en_passant_square();
    if (!square.has_value()) {
        return false;
    }
    const int target = square_index(*square);
    for (const auto& move : position.legal_moves()) {
        if (move.to() != target || move.from() % 8 == target % 8) {
            continue;
        }
        const char piece = position.piece_at(move.from() % 8, move.from() / 8 + 1);
        if (piece == 'P' || piece == 'p') {
            return true;
        }
    }
    return false;
}

std::string escape_tag_value(const std::string_view value) {
    std::string escaped;
    escaped.reserve(value.size());
    for (const char ch : value) {
        if (ch == '\\' || ch == '"') {
            escaped.push_back('\\');
        }
        escaped.push_back(ch);
    }
    return escaped;
}

std::optional<unsigned> symbolic_nag(const std::string_view text) noexcept {
    if (text == "!") {
        return 1;
    }
    if (text == "?") {
        return 2;
    }
    if (text == "!!") {
        return 3;
    }
    if (text == "??") {
        return 4;
    }
    if (text == "!?") {
        return 5;
    }
    if (text == "?!") {
        return 6;
    }
    return std::nullopt;
}

std::optional<GameResult> result_from_marker(
    const std::string_view marker) noexcept {
    if (marker == "*") {
        return GameResult::ongoing;
    }
    if (marker == "1-0") {
        return GameResult::white_win;
    }
    if (marker == "0-1") {
        return GameResult::black_win;
    }
    if (marker == "1/2-1/2") {
        return GameResult::draw;
    }
    return std::nullopt;
}

std::string error_at(const std::size_t line, const std::size_t column,
                     const std::string_view message) {
    return "PGN line " + std::to_string(line) + ", column " +
           std::to_string(column) + ": " + std::string(message);
}

enum class TokenKind {
    end,
    symbol,
    comment,
    left_parenthesis,
    right_parenthesis,
};

struct Token final {
    TokenKind kind = TokenKind::end;
    std::string text;
    PgnCommentStyle comment_style = PgnCommentStyle::brace;
    std::size_t line = 1;
    std::size_t column = 1;
};

class PgnReader final {
  public:
    explicit PgnReader(const std::string_view input) : input_(input) {}

    [[nodiscard]] std::vector<PgnTag> read_tags() {
        std::vector<PgnTag> tags;
        std::set<std::string> names;
        skip_ignored();
        while (!at_end() && peek() == '[') {
            const std::size_t tag_line = line_;
            const std::size_t tag_column = column_;
            take();
            skip_horizontal();

            std::string name;
            while (!at_end() &&
                   (is_ascii_alpha(peek()) || is_ascii_digit(peek()) ||
                    peek() == '_')) {
                name.push_back(take());
            }
            if (!valid_tag_name(name)) {
                fail_at(tag_line, tag_column, "invalid or empty tag name");
            }
            if (at_end() || !is_ascii_space(peek())) {
                fail("expected whitespace after tag name");
            }
            skip_space();
            if (at_end() || take() != '"') {
                fail("expected quoted PGN tag value");
            }

            std::string value;
            bool closed = false;
            while (!at_end()) {
                const char ch = take();
                if (ch == '\r' || ch == '\n') {
                    fail("line break in PGN tag value");
                }
                if (ch == '"') {
                    closed = true;
                    break;
                }
                if (ch == '\\') {
                    if (at_end()) {
                        fail("dangling escape in PGN tag value");
                    }
                    const char escaped = take();
                    if (escaped != '\\' && escaped != '"') {
                        fail("PGN tag escape must precede '\\' or '\"'");
                    }
                    value.push_back(escaped);
                } else {
                    value.push_back(ch);
                }
            }
            if (!closed) {
                fail_at(tag_line, tag_column, "unterminated PGN tag value");
            }
            skip_horizontal();
            if (at_end() || take() != ']') {
                fail("expected ']' after PGN tag value");
            }
            if (!names.insert(name).second) {
                fail_at(tag_line, tag_column,
                        "duplicate PGN tag '" + name + "'");
            }
            tags.push_back(PgnTag{std::move(name), std::move(value)});
            skip_ignored();
        }
        return tags;
    }

    [[nodiscard]] Token next_token() {
        skip_ignored();
        if (at_end()) {
            return Token{TokenKind::end, {}, PgnCommentStyle::brace, line_,
                         column_};
        }

        const std::size_t token_line = line_;
        const std::size_t token_column = column_;
        const char ch = peek();
        if (ch == '(') {
            take();
            return Token{TokenKind::left_parenthesis, {},
                         PgnCommentStyle::brace, token_line, token_column};
        }
        if (ch == ')') {
            take();
            return Token{TokenKind::right_parenthesis, {},
                         PgnCommentStyle::brace, token_line, token_column};
        }
        if (ch == '{') {
            take();
            std::string text;
            while (!at_end() && peek() != '}') {
                text.push_back(take());
            }
            if (at_end()) {
                fail_at(token_line, token_column,
                        "unterminated brace comment");
            }
            take();
            return Token{TokenKind::comment, std::move(text),
                         PgnCommentStyle::brace, token_line, token_column};
        }
        if (ch == ';') {
            take();
            std::string text;
            while (!at_end() && peek() != '\r' && peek() != '\n') {
                text.push_back(take());
            }
            return Token{TokenKind::comment, std::move(text),
                         PgnCommentStyle::line, token_line, token_column};
        }
        if (ch == '}' || ch == '[' || ch == ']') {
            fail("unexpected punctuation in PGN movetext");
        }

        std::string symbol;
        while (!at_end()) {
            const char current = peek();
            if (is_ascii_space(current) || current == '(' || current == ')' ||
                current == '{' || current == '}' || current == ';' ||
                current == '[' || current == ']') {
                break;
            }
            symbol.push_back(take());
        }
        if (symbol.empty()) {
            fail("expected PGN token");
        }
        return Token{TokenKind::symbol, std::move(symbol),
                     PgnCommentStyle::brace, token_line, token_column};
    }

  private:
    std::string_view input_;
    std::size_t offset_ = 0;
    std::size_t line_ = 1;
    std::size_t column_ = 1;

    [[nodiscard]] bool at_end() const noexcept {
        return offset_ >= input_.size();
    }

    [[nodiscard]] char peek() const { return input_[offset_]; }

    char take() {
        if (at_end()) {
            fail("unexpected end of PGN");
        }
        const char ch = input_[offset_++];
        if (ch == '\0') {
            fail("NUL byte is not permitted");
        }
        if (ch == '\n') {
            ++line_;
            column_ = 1;
        } else {
            ++column_;
        }
        return ch;
    }

    void skip_horizontal() {
        while (!at_end() && is_ascii_horizontal_space(peek())) {
            take();
        }
    }

    void skip_space() {
        while (!at_end() && is_ascii_space(peek())) {
            take();
        }
    }

    void skip_ignored() {
        while (true) {
            skip_space();
            if (!at_end() && column_ == 1 && peek() == '%') {
                while (!at_end() && peek() != '\n') {
                    take();
                }
                continue;
            }
            return;
        }
    }

    [[noreturn]] void fail(const std::string_view message) const {
        fail_at(line_, column_, message);
    }

    [[noreturn]] static void fail_at(const std::size_t line,
                                     const std::size_t column,
                                     const std::string_view message) {
        throw PgnError(error_at(line, column, message));
    }
};

struct MoveNumber final {
    std::uint64_t number = 0;
    unsigned dots = 0;
    std::string remainder;
};

std::optional<MoveNumber> split_move_number(const Token& token) {
    std::size_t cursor = 0;
    while (cursor < token.text.size() && is_ascii_digit(token.text[cursor])) {
        ++cursor;
    }
    if (cursor == 0 || cursor == token.text.size() ||
        token.text[cursor] != '.') {
        return std::nullopt;
    }

    std::uint64_t number = 0;
    const auto [end, error] =
        std::from_chars(token.text.data(), token.text.data() + cursor, number);
    if (error != std::errc{} || end != token.text.data() + cursor ||
        number == 0) {
        throw PgnError(
            error_at(token.line, token.column, "invalid move number"));
    }
    const std::size_t dots_begin = cursor;
    while (cursor < token.text.size() && token.text[cursor] == '.') {
        ++cursor;
    }
    const auto dot_count = cursor - dots_begin;
    if (dot_count != 1 && dot_count != 3) {
        throw PgnError(error_at(
            token.line, token.column,
            "move number must use one dot for White or three for Black"));
    }
    return MoveNumber{number, static_cast<unsigned>(dot_count),
                      token.text.substr(cursor)};
}

unsigned parse_nag(const Token& token, const std::string_view text) {
    if (text.size() < 2 || text.front() != '$') {
        throw PgnError(
            error_at(token.line, token.column, "malformed numeric NAG"));
    }
    unsigned value = 0;
    const auto [end, error] =
        std::from_chars(text.data() + 1, text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() ||
        value > maximum_nag) {
        throw PgnError(error_at(
            token.line, token.column,
            "numeric NAG must be an integer from $0 through $255"));
    }
    return value;
}

bool was_en_passant(const Variation& variation) {
    if (variation.empty()) {
        return false;
    }
    const auto& positions = variation.position_history();
    const auto& move = variation.plies().back().move;
    const Position& before = positions[positions.size() - 2];
    const char piece = before.piece_at(move.from() % 8, move.from() / 8 + 1);
    return (piece == 'P' || piece == 'p') &&
           move.from() % 8 != move.to() % 8 &&
           before.piece_at(move.to() % 8, move.to() / 8 + 1) == '.';
}

struct RepetitionPrefix final {
    const RepetitionPrefix* earlier = nullptr;
    const std::vector<Position>* positions = nullptr;
    std::size_t count = 0;
};

bool is_automatically_terminal(const Variation& variation,
                               const RepetitionPrefix* prefix) {
    const Position& position = variation.current_position();
    if (position.is_checkmate() || position.is_stalemate() ||
        position.is_insufficient_material() || position.halfmove_clock() >= 150) {
        return true;
    }

    const std::string key = repetition_key(position);
    std::size_t occurrences = 0;
    for (auto segment = prefix; segment != nullptr;
         segment = segment->earlier) {
        for (std::size_t index = 0; index < segment->count; ++index) {
            if (repetition_key(segment->positions->at(index)) == key &&
                ++occurrences >= 5) {
                return true;
            }
        }
    }
    for (const auto& previous : variation.position_history()) {
        if (repetition_key(previous) == key && ++occurrences >= 5) {
            return true;
        }
    }
    return false;
}

class MovetextParser final {
  public:
    explicit MovetextParser(PgnReader& reader) : reader_(reader) {}

    [[nodiscard]] Variation parse(const Position& starting_position) {
        Variation main_line =
            parse_variation(starting_position, false, 0, nullptr);
        if (!result_marker_.has_value()) {
            const Token& token = peek();
            throw PgnError(error_at(token.line, token.column,
                                    "movetext has no result marker"));
        }
        while (peek().kind == TokenKind::comment) {
            const Token comment = take();
            trailing_comments_.push_back(
                PgnComment{comment.text, comment.comment_style});
        }
        const Token& final = peek();
        if (final.kind != TokenKind::end) {
            throw PgnError(error_at(
                final.line, final.column,
                "only comments may follow the PGN result marker"));
        }
        return main_line;
    }

    [[nodiscard]] const std::string& result_marker() const {
        return *result_marker_;
    }

    [[nodiscard]] const std::vector<PgnComment>& trailing_comments() const {
        return trailing_comments_;
    }

  private:
    PgnReader& reader_;
    std::optional<Token> lookahead_;
    std::optional<std::string> result_marker_;
    std::vector<PgnComment> trailing_comments_;

    [[nodiscard]] const Token& peek() {
        if (!lookahead_.has_value()) {
            lookahead_ = reader_.next_token();
        }
        return *lookahead_;
    }

    Token take() {
        const Token token = peek();
        lookahead_.reset();
        return token;
    }

    [[noreturn]] static void fail(const Token& token,
                                  const std::string_view message) {
        throw PgnError(error_at(token.line, token.column, message));
    }

    void add_nag(Variation& variation, const Token& token,
                 const unsigned nag) {
        if (variation.empty()) {
            fail(token, "NAG has no preceding move");
        }
        try {
            variation.add_nag(nag);
        } catch (const std::exception& error) {
            fail(token, error.what());
        }
    }

    void play_san(Variation& variation, const Token& token, std::string san,
                  const RepetitionPrefix* prefix) {
        if (is_automatically_terminal(variation, prefix)) {
            fail(token, "movetext continues after an automatic terminal position");
        }

        std::optional<unsigned> nag;
        const auto dollar = san.find('$');
        if (dollar != std::string::npos) {
            if (san.find('$', dollar + 1) != std::string::npos) {
                fail(token, "move has more than one attached NAG");
            }
            nag = parse_nag(token, std::string_view(san).substr(dollar));
            san.erase(dollar);
        } else {
            constexpr std::string_view glyphs[] = {"!!", "??", "!?", "?!",
                                                   "!",  "?"};
            for (const auto glyph : glyphs) {
                if (san.size() >= glyph.size() &&
                    std::string_view(san).substr(san.size() - glyph.size()) ==
                        glyph) {
                    nag = symbolic_nag(glyph);
                    san.erase(san.size() - glyph.size());
                    break;
                }
            }
        }
        if (san.empty() || san.back() == '!' || san.back() == '?') {
            fail(token, "malformed symbolic annotation on SAN move");
        }

        try {
            variation.play_san(san);
        } catch (const std::exception& error) {
            fail(token, "illegal SAN '" + san + "': " + error.what());
        }
        if (nag.has_value()) {
            variation.add_nag(*nag);
        }
    }

    void process_symbol(Variation& variation, const Token& token,
                        const bool nested, const RepetitionPrefix* prefix) {
        std::string symbol = token.text;
        if (const auto move_number = split_move_number(token);
            move_number.has_value()) {
            const auto expected_number =
                variation.current_position().fullmove_number();
            const unsigned expected_dots =
                variation.current_position().side_to_move() == Colour::white
                    ? 1U
                    : 3U;
            if (move_number->number != expected_number ||
                move_number->dots != expected_dots) {
                fail(token, "move number does not match the current position");
            }
            symbol = move_number->remainder;
            if (symbol.empty()) {
                return;
            }
        }

        if (const auto result = result_from_marker(symbol);
            result.has_value()) {
            if (nested) {
                fail(token, "result marker is not allowed inside a variation");
            }
            result_marker_ = symbol;
            return;
        }

        if (symbol == "e.p." || symbol == "ep") {
            if (!was_en_passant(variation)) {
                fail(token, "en-passant suffix does not follow an en-passant move");
            }
            return;
        }
        if (!symbol.empty() && symbol.front() == '$') {
            add_nag(variation, token, parse_nag(token, symbol));
            return;
        }
        if (const auto nag = symbolic_nag(symbol); nag.has_value()) {
            add_nag(variation, token, *nag);
            return;
        }
        play_san(variation, token, std::move(symbol), prefix);
    }

    [[nodiscard]] Variation parse_variation(const Position& starting_position,
                                            const bool nested,
                                            const unsigned depth,
                                            const RepetitionPrefix* prefix) {
        Variation variation(starting_position);
        while (true) {
            const Token token = take();
            switch (token.kind) {
            case TokenKind::end:
                if (nested) {
                    fail(token, "unterminated variation");
                }
                return variation;
            case TokenKind::right_parenthesis:
                if (!nested) {
                    fail(token, "unmatched ')' in movetext");
                }
                if (variation.empty()) {
                    fail(token, "variation contains no move");
                }
                return variation;
            case TokenKind::left_parenthesis: {
                if (variation.empty()) {
                    fail(token, "variation has no preceding move to replace");
                }
                if (depth >= maximum_variation_depth) {
                    fail(token, "variation nesting exceeds 64 levels");
                }
                const auto& history = variation.position_history();
                const RepetitionPrefix branch_prefix{
                    prefix, &history, history.size() - 2};
                Variation branch =
                    parse_variation(history[history.size() - 2], true,
                                    depth + 1, &branch_prefix);
                try {
                    variation.add_variation(std::move(branch));
                } catch (const std::exception& error) {
                    fail(token, error.what());
                }
                break;
            }
            case TokenKind::comment:
                try {
                    variation.add_comment(
                        PgnComment{token.text, token.comment_style});
                } catch (const std::exception& error) {
                    fail(token, error.what());
                }
                break;
            case TokenKind::symbol:
                process_symbol(variation, token, nested, prefix);
                if (result_marker_.has_value()) {
                    return variation;
                }
                break;
            }
        }
    }
};

class MovetextWriter final {
  public:
    void write_variation(const Variation& variation) {
        for (const auto& comment : variation.leading_comments()) {
            write_comment(comment);
        }
        for (std::size_t index = 0; index < variation.plies().size(); ++index) {
            const Position& before = variation.position_history()[index];
            if (before.side_to_move() == Colour::white) {
                word(std::to_string(before.fullmove_number()) + ".");
            } else if (index == 0) {
                word(std::to_string(before.fullmove_number()) + "...");
            }

            const auto& ply = variation.plies()[index];
            word(ply.san);
            for (const unsigned nag : ply.nags) {
                word("$" + std::to_string(nag));
            }
            for (const auto& comment : ply.comments) {
                write_comment(comment);
            }
            for (const auto& branch : ply.variations) {
                word("(");
                write_variation(branch);
                close_parenthesis();
            }
        }
    }

    void word(const std::string_view value) {
        if (!text_.empty() && text_.back() != ' ' && text_.back() != '\n' &&
            text_.back() != '(') {
            text_.push_back(' ');
        }
        text_.append(value);
    }

    void write_comment(const PgnComment& comment) {
        if (comment.style == PgnCommentStyle::line) {
            if (!text_.empty() && text_.back() != ' ' && text_.back() != '\n' &&
                text_.back() != '(') {
                text_.push_back(' ');
            }
            text_.push_back(';');
            text_ += comment.text;
            text_.push_back('\n');
            return;
        }
        word("{" + comment.text + "}");
    }

    [[nodiscard]] const std::string& text() const noexcept { return text_; }

  private:
    std::string text_;

    void close_parenthesis() {
        while (!text_.empty() && text_.back() == ' ') {
            text_.pop_back();
        }
        text_.push_back(')');
    }
};

std::optional<std::string_view> find_tag(const std::vector<PgnTag>& tags,
                                         const std::string_view name) {
    const auto found = std::find_if(tags.begin(), tags.end(),
                                    [name](const PgnTag& tag) {
                                        return tag.name == name;
                                    });
    if (found == tags.end()) {
        return std::nullopt;
    }
    return found->value;
}

void upsert_tag(std::vector<PgnTag>& tags, std::string name,
                std::string value) {
    const auto found = std::find_if(tags.begin(), tags.end(),
                                    [&name](const PgnTag& tag) {
                                        return tag.name == name;
                                    });
    if (found == tags.end()) {
        tags.push_back(PgnTag{std::move(name), std::move(value)});
    } else {
        found->value = std::move(value);
    }
}

} // namespace

Variation::Variation() : Variation(Position::initial()) {}

Variation::Variation(Position starting_position) {
    positions_.push_back(std::move(starting_position));
}

void Variation::play(const Move& move) {
    const Position& before = current_position();
    const std::string notation = before.san(move);
    Position after = before.play(move);
    plies_.push_back(Ply{move, notation, {}, {}, {}});
    positions_.push_back(std::move(after));
}

void Variation::play_uci(const std::string_view move) {
    play(current_position().parse_uci(move));
}

void Variation::play_san(const std::string_view move) {
    play(current_position().parse_san(move));
}

void Variation::add_nag(const unsigned nag) {
    if (plies_.empty()) {
        throw std::logic_error("cannot annotate a variation before its first move");
    }
    if (nag > maximum_nag) {
        throw std::invalid_argument("numeric NAG must be from 0 through 255");
    }
    plies_.back().nags.push_back(nag);
}

void Variation::add_comment(PgnComment comment) {
    validate_comment(comment);
    if (plies_.empty()) {
        leading_comments_.push_back(std::move(comment));
    } else {
        plies_.back().comments.push_back(std::move(comment));
    }
}

void Variation::add_variation(Variation variation) {
    if (plies_.empty()) {
        throw std::logic_error("cannot branch before a move");
    }
    const Position& expected = positions_[positions_.size() - 2];
    if (variation.starting_position().fen() != expected.fen()) {
        throw std::invalid_argument(
            "variation must start before the move it replaces");
    }
    plies_.back().variations.push_back(std::move(variation));
}

const Position& Variation::starting_position() const noexcept {
    return positions_.front();
}

const Position& Variation::current_position() const noexcept {
    return positions_.back();
}

const std::vector<Position>& Variation::position_history() const noexcept {
    return positions_;
}

const std::vector<Variation::Ply>& Variation::plies() const noexcept {
    return plies_;
}

const std::vector<PgnComment>& Variation::leading_comments() const noexcept {
    return leading_comments_;
}

bool Variation::empty() const noexcept { return plies_.empty(); }

std::size_t Variation::size() const noexcept { return plies_.size(); }

Game::Game() : Game(Position::initial()) {}

Game::Game(Position starting_position)
    : main_line_(std::move(starting_position)) {}

void Game::play(const Move& move) {
    if (is_finished()) {
        throw std::logic_error("cannot play a move after the game has ended");
    }
    main_line_.play(move);
}

void Game::play_uci(const std::string_view move) {
    play(current_position().parse_uci(move));
}

void Game::play_san(const std::string_view move) {
    play(current_position().parse_san(move));
}

void Game::add_nag(const unsigned nag) { main_line_.add_nag(nag); }

void Game::add_comment(PgnComment comment) {
    main_line_.add_comment(std::move(comment));
}

void Game::add_variation(Variation variation) {
    main_line_.add_variation(std::move(variation));
}

void Game::add_trailing_comment(PgnComment comment) {
    validate_comment(comment);
    trailing_comments_.push_back(std::move(comment));
}

const Position& Game::starting_position() const noexcept {
    return main_line_.starting_position();
}

const Position& Game::current_position() const noexcept {
    return main_line_.current_position();
}

const std::vector<Position>& Game::position_history() const noexcept {
    return main_line_.position_history();
}

const Variation& Game::main_line() const noexcept { return main_line_; }

std::size_t Game::current_repetition_count() const {
    const std::string current = repetition_key(current_position());
    return static_cast<std::size_t>(std::count_if(
        position_history().begin(), position_history().end(),
        [&current](const Position& position) {
            return repetition_key(position) == current;
        }));
}

bool Game::can_claim_threefold_repetition() const {
    return current_repetition_count() >= 3;
}

bool Game::is_fivefold_repetition() const {
    return current_repetition_count() >= 5;
}

bool Game::can_claim_fifty_move_draw() const noexcept {
    return current_position().halfmove_clock() >= 100;
}

bool Game::is_seventy_five_move_draw() const noexcept {
    return current_position().halfmove_clock() >= 150;
}

GameOutcome Game::automatic_outcome() const {
    if (current_position().is_checkmate()) {
        return {current_position().side_to_move() == Colour::white
                    ? GameResult::black_win
                    : GameResult::white_win,
                Termination::checkmate};
    }
    if (current_position().is_stalemate()) {
        return {GameResult::draw, Termination::stalemate};
    }
    if (current_position().is_insufficient_material()) {
        return {GameResult::draw, Termination::insufficient_material};
    }
    if (is_fivefold_repetition()) {
        return {GameResult::draw, Termination::fivefold_repetition};
    }
    if (is_seventy_five_move_draw()) {
        return {GameResult::draw, Termination::seventy_five_move_rule};
    }
    return {};
}

GameOutcome Game::outcome() const {
    const GameOutcome automatic = automatic_outcome();
    if (automatic.result != GameResult::ongoing) {
        return automatic;
    }
    return declared_outcome_.value_or(GameOutcome{});
}

bool Game::is_finished() const {
    return outcome().result != GameResult::ongoing;
}

void Game::claim_draw(const Termination rule) {
    if (is_finished()) {
        throw std::logic_error("cannot claim a draw after the game has ended");
    }
    if (rule == Termination::threefold_repetition) {
        if (!can_claim_threefold_repetition()) {
            throw std::logic_error("threefold repetition is not available");
        }
    } else if (rule == Termination::fifty_move_rule) {
        if (!can_claim_fifty_move_draw()) {
            throw std::logic_error("fifty-move draw is not available");
        }
    } else {
        throw std::invalid_argument(
            "draw claim must be threefold repetition or the fifty-move rule");
    }
    declared_outcome_ = GameOutcome{GameResult::draw, rule};
}

void Game::declare_result(const GameResult result) {
    if (result == GameResult::ongoing) {
        declared_outcome_.reset();
        return;
    }
    const GameOutcome automatic = automatic_outcome();
    if (automatic.result != GameResult::ongoing &&
        automatic.result != result) {
        throw std::logic_error("declared result contradicts the board position");
    }
    declared_outcome_ = GameOutcome{result, Termination::declared};
}

const std::vector<PgnTag>& Game::tags() const noexcept { return tags_; }

std::optional<std::string_view> Game::tag(
    const std::string_view name) const noexcept {
    return find_tag(tags_, name);
}

void Game::set_tag(std::string name, std::string value) {
    validate_tag(name, value);
    upsert_tag(tags_, std::move(name), std::move(value));
}

bool Game::remove_tag(const std::string_view name) {
    const auto found =
        std::find_if(tags_.begin(), tags_.end(),
                     [name](const PgnTag& tag) { return tag.name == name; });
    if (found == tags_.end()) {
        return false;
    }
    tags_.erase(found);
    return true;
}

const std::vector<PgnComment>& Game::trailing_comments() const noexcept {
    return trailing_comments_;
}

std::string Game::pgn() const {
    std::vector<PgnTag> output_tags = tags_;
    const std::string initial = Position::initial().fen();
    if (starting_position().fen() != initial) {
        upsert_tag(output_tags, "SetUp", "1");
        upsert_tag(output_tags, "FEN", starting_position().fen());
    } else {
        output_tags.erase(
            std::remove_if(output_tags.begin(), output_tags.end(),
                           [](const PgnTag& tag_value) {
                               return tag_value.name == "SetUp" ||
                                      tag_value.name == "FEN";
                           }),
            output_tags.end());
    }
    upsert_tag(output_tags, "Result", std::string(pgn_result(outcome().result)));

    std::ostringstream output;
    for (const auto& tag_value : output_tags) {
        validate_tag(tag_value.name, tag_value.value);
        output << '[' << tag_value.name << " \""
               << escape_tag_value(tag_value.value) << "\"]\n";
    }
    output << '\n';

    MovetextWriter writer;
    writer.write_variation(main_line_);
    writer.word(pgn_result(outcome().result));
    for (const auto& comment : trailing_comments_) {
        writer.write_comment(comment);
    }
    output << writer.text() << '\n';
    return output.str();
}

Game Game::from_pgn(const std::string_view text) {
    try {
        if (text.size() > maximum_pgn_size) {
            throw PgnError("PGN input exceeds 8 MiB limit");
        }
        if (has_unsafe_utf8(text) ||
            std::any_of(text.begin(), text.end(), [](const char ch) {
                const auto byte = static_cast<unsigned char>(ch);
                return (byte < 0x20U && !is_ascii_space(ch)) || byte == 0x7fU;
            })) {
            throw PgnError(
                "PGN input contains invalid UTF-8 or a control byte");
        }
        PgnReader reader(text);
        std::vector<PgnTag> parsed_tags = reader.read_tags();

        const auto setup = find_tag(parsed_tags, "SetUp");
        const auto fen = find_tag(parsed_tags, "FEN");
        if (setup.has_value() && *setup != "0" && *setup != "1") {
            throw PgnError("PGN SetUp tag must be \"0\" or \"1\"");
        }
        if (setup == "1" && !fen.has_value()) {
            throw PgnError("PGN SetUp \"1\" requires a FEN tag");
        }
        if (fen.has_value() && setup != "1") {
            throw PgnError("PGN FEN tag requires SetUp \"1\"");
        }

        Position starting_position = Position::initial();
        if (fen.has_value()) {
            try {
                starting_position = Position::from_fen(*fen);
            } catch (const std::exception& error) {
                throw PgnError("invalid PGN FEN tag: " +
                               std::string(error.what()));
            }
        }

        MovetextParser parser(reader);
        Variation main_line = parser.parse(starting_position);
        const auto marker_result =
            result_from_marker(parser.result_marker());
        if (!marker_result.has_value()) {
            throw PgnError("invalid PGN result marker");
        }
        if (const auto result_tag = find_tag(parsed_tags, "Result");
            result_tag.has_value() && *result_tag != parser.result_marker()) {
            throw PgnError(
                "PGN Result tag contradicts the movetext result marker");
        }

        Game game(std::move(starting_position));
        game.main_line_ = std::move(main_line);
        game.tags_ = std::move(parsed_tags);
        game.trailing_comments_ = parser.trailing_comments();

        const GameOutcome automatic = game.automatic_outcome();
        if (*marker_result == GameResult::ongoing) {
            if (automatic.result != GameResult::ongoing) {
                throw PgnError(
                    "unfinished result marker contradicts a terminal position");
            }
        } else if (automatic.result != GameResult::ongoing) {
            if (automatic.result != *marker_result) {
                throw PgnError(
                    "PGN result marker contradicts the terminal position");
            }
        } else if (*marker_result == GameResult::draw &&
                   game.can_claim_threefold_repetition()) {
            game.declared_outcome_ =
                GameOutcome{GameResult::draw,
                            Termination::threefold_repetition};
        } else if (*marker_result == GameResult::draw &&
                   game.can_claim_fifty_move_draw()) {
            game.declared_outcome_ =
                GameOutcome{GameResult::draw, Termination::fifty_move_rule};
        } else {
            game.declared_outcome_ =
                GameOutcome{*marker_result, Termination::declared};
        }
        return game;
    } catch (const PgnError&) {
        throw;
    } catch (const std::exception& error) {
        throw PgnError("PGN import failed: " + std::string(error.what()));
    }
}

std::string repetition_key(const Position& position) {
    const std::string fen = position.fen();
    const auto fields = fen_fields(fen);
    std::string key;
    key.reserve(fields[0].size() + fields[1].size() + fields[2].size() +
                fields[3].size() + 3);
    key.append(fields[0]);
    key.push_back(' ');
    key.append(fields[1]);
    key.push_back(' ');
    key.append(fields[2]);
    key.push_back(' ');
    if (has_legal_en_passant_capture(position)) {
        key.append(fields[3]);
    } else {
        key.push_back('-');
    }
    return key;
}

std::string_view pgn_result(const GameResult result) noexcept {
    switch (result) {
    case GameResult::white_win:
        return "1-0";
    case GameResult::black_win:
        return "0-1";
    case GameResult::draw:
        return "1/2-1/2";
    case GameResult::ongoing:
        return "*";
    }
    return "*";
}

} // namespace rook
