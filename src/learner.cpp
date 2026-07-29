#include "rook/learner.hpp"

#include "rook/text.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <iomanip>
#include <initializer_list>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>

#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace rook {

namespace {

constexpr std::int64_t seconds_per_day = 86'400;
constexpr std::uint32_t maximum_interval_days = 365;
constexpr std::uint64_t maximum_hints = 1'000'000;
constexpr std::uint64_t maximum_elapsed_milliseconds =
    31ULL * 24ULL * 60ULL * 60ULL * 1'000ULL;
constexpr std::size_t maximum_text_size = 256U * 1'024U;
constexpr std::size_t maximum_identifier_size = 512;
constexpr std::size_t maximum_event_size = 1U * 1'024U * 1'024U;
constexpr std::uintmax_t maximum_event_log_size =
    256U * 1'024U * 1'024U;
constexpr std::size_t maximum_bookmark_fields = 256;
constexpr std::uint16_t full_strength = 1'000;

[[nodiscard]] std::size_t evidence_index(const EvidenceKind kind) noexcept {
    switch (kind) {
        case EvidenceKind::recognition:
            return 0;
        case EvidenceKind::explanation:
            return 1;
        case EvidenceKind::calculation:
            return 2;
        case EvidenceKind::execution:
            return 3;
        case EvidenceKind::transfer:
            return 4;
        case EvidenceKind::retention:
            return 5;
    }
    return 0;
}

[[nodiscard]] EvidenceKind evidence_at(const std::size_t index) noexcept {
    constexpr std::array<EvidenceKind, evidence_dimension_count> kinds = {
        EvidenceKind::recognition,
        EvidenceKind::explanation,
        EvidenceKind::calculation,
        EvidenceKind::execution,
        EvidenceKind::transfer,
        EvidenceKind::retention,
    };
    return kinds[index < kinds.size() ? index : 0];
}

template <typename Integer>
[[nodiscard]] Integer saturated_add(const Integer left,
                                    const Integer right) noexcept {
    static_assert(std::numeric_limits<Integer>::is_integer);
    static_assert(!std::numeric_limits<Integer>::is_signed);
    const auto maximum = std::numeric_limits<Integer>::max();
    return right > maximum - left ? maximum
                                  : static_cast<Integer>(left + right);
}

[[nodiscard]] std::int64_t due_time(const std::int64_t at_unix,
                                    const std::uint32_t interval_days) noexcept {
    if (at_unix < 0) {
        return 0;
    }
    const auto days = static_cast<std::int64_t>(interval_days);
    if (days > (std::numeric_limits<std::int64_t>::max() - at_unix) /
                   seconds_per_day) {
        return std::numeric_limits<std::int64_t>::max();
    }
    return at_unix + days * seconds_per_day;
}

void validate_identifier(const std::string_view value,
                         const std::string_view field) {
    if (value.empty()) {
        throw std::invalid_argument(std::string(field) + " cannot be empty");
    }
    if (value.size() > maximum_identifier_size) {
        throw std::invalid_argument(std::string(field) + " is too long");
    }
    if (has_unsafe_utf8(value)) {
        throw std::invalid_argument(std::string(field) +
                                    " contains invalid UTF-8 or a control byte");
    }
    for (const char raw : value) {
        const auto ch = static_cast<unsigned char>(raw);
        if (ch <= 0x20U || ch == 0x7fU) {
            throw std::invalid_argument(std::string(field) +
                                        " contains whitespace or a control byte");
        }
    }
}

void validate_text(const std::string_view value,
                   const std::string_view field,
                   const bool permit_empty = false) {
    if (!permit_empty && value.empty()) {
        throw std::invalid_argument(std::string(field) + " cannot be empty");
    }
    if (value.size() > maximum_text_size) {
        throw std::invalid_argument(std::string(field) + " is too long");
    }
    if (has_unsafe_utf8(value)) {
        throw std::invalid_argument(std::string(field) +
                                    " contains invalid UTF-8 or a control byte");
    }
    for (const char raw : value) {
        const auto ch = static_cast<unsigned char>(raw);
        if (ch < 0x20U || ch == 0x7fU) {
            throw std::invalid_argument(std::string(field) +
                                        " contains a control byte");
        }
    }
}

void validate_confidence(const std::optional<unsigned> confidence) {
    if (confidence.has_value() && *confidence > 100U) {
        throw std::invalid_argument("confidence must be between 0 and 100");
    }
}

Attempt normalise_attempt(Attempt attempt,
                          const std::int64_t now,
                          const bool supply_time) {
    validate_identifier(attempt.lesson, "attempt lesson");
    validate_identifier(attempt.checkpoint, "attempt checkpoint");
    validate_identifier(attempt.content_revision, "attempt content revision");
    validate_identifier(attempt.skill, "attempt skill");
    validate_text(attempt.response, "attempt response");
    validate_confidence(attempt.confidence);
    if (attempt.at_unix < 0) {
        throw std::invalid_argument("attempt time cannot be negative");
    }
    if (supply_time && attempt.at_unix == 0) {
        attempt.at_unix = now;
    }
    attempt.hints = std::min(attempt.hints, maximum_hints);
    attempt.elapsed_milliseconds =
        std::min(attempt.elapsed_milliseconds, maximum_elapsed_milliseconds);
    return attempt;
}

DecisionTrace normalise_trace(DecisionTrace trace,
                              const std::int64_t now,
                              const bool supply_time) {
    validate_identifier(trace.kind, "trace kind");
    validate_identifier(trace.lesson, "trace lesson");
    validate_identifier(trace.checkpoint, "trace checkpoint");
    validate_identifier(trace.content_revision, "trace content revision");
    validate_identifier(trace.skill, "trace skill");
    validate_text(trace.response, "trace response");
    validate_confidence(trace.confidence);
    if (trace.at_unix < 0) {
        throw std::invalid_argument("trace time cannot be negative");
    }
    if (supply_time && trace.at_unix == 0) {
        trace.at_unix = now;
    }
    trace.hints = std::min(trace.hints, maximum_hints);
    trace.elapsed_milliseconds =
        std::min(trace.elapsed_milliseconds, maximum_elapsed_milliseconds);
    return trace;
}

SessionBookmark normalise_bookmark(SessionBookmark bookmark,
                                   const std::int64_t now,
                                   const bool supply_time) {
    validate_identifier(bookmark.name, "bookmark name");
    if (bookmark.values.size() > maximum_bookmark_fields) {
        throw std::invalid_argument("bookmark has too many fields");
    }
    for (const auto& [key, value] : bookmark.values) {
        validate_identifier(key, "bookmark field name");
        validate_text(value, "bookmark field value", true);
    }
    if (bookmark.at_unix < 0) {
        throw std::invalid_argument("bookmark time cannot be negative");
    }
    if (supply_time && bookmark.at_unix == 0) {
        bookmark.at_unix = now;
    }
    return bookmark;
}

[[nodiscard]] std::string json_string(const std::string_view value) {
    static constexpr char hexadecimal[] = "0123456789abcdef";
    std::string result;
    result.reserve(value.size() + 2);
    result.push_back('"');
    for (const char raw : value) {
        const auto ch = static_cast<unsigned char>(raw);
        switch (ch) {
            case '"':
                result += "\\\"";
                break;
            case '\\':
                result += "\\\\";
                break;
            case '\b':
                result += "\\b";
                break;
            case '\f':
                result += "\\f";
                break;
            case '\n':
                result += "\\n";
                break;
            case '\r':
                result += "\\r";
                break;
            case '\t':
                result += "\\t";
                break;
            default:
                if (ch < 0x20U) {
                    result += "\\u00";
                    result.push_back(hexadecimal[(ch >> 4U) & 0x0fU]);
                    result.push_back(hexadecimal[ch & 0x0fU]);
                } else {
                    result.push_back(static_cast<char>(ch));
                }
        }
    }
    result.push_back('"');
    return result;
}

[[nodiscard]] std::string projection_text(const std::string_view value) {
    std::string result;
    result.reserve(value.size());
    for (const char raw : value) {
        const auto ch = static_cast<unsigned char>(raw);
        switch (ch) {
            case '\\':
                result += "\\\\";
                break;
            case '\t':
                result += "\\t";
                break;
            case '\n':
                result += "\\n";
                break;
            case '\r':
                result += "\\r";
                break;
            default:
                if (ch < 0x20U || ch == 0x7fU) {
                    result.push_back('?');
                } else {
                    result.push_back(static_cast<char>(ch));
                }
        }
    }
    return result;
}

struct JsonValue {
    enum class Kind {
        string,
        integer,
        boolean,
        string_object,
    };

    Kind kind = Kind::string;
    std::string text;
    std::int64_t integer = 0;
    bool boolean = false;
    std::map<std::string, std::string> object;
};

using JsonObject = std::map<std::string, JsonValue>;

class JsonParser final {
  public:
    explicit JsonParser(const std::string_view input) : input_(input) {}

    [[nodiscard]] JsonObject parse() {
        skip_space();
        JsonObject result = parse_object();
        skip_space();
        if (position_ != input_.size()) {
            fail("trailing data");
        }
        return result;
    }

  private:
    std::string_view input_;
    std::size_t position_ = 0;

    [[noreturn]] void fail(const std::string_view message) const {
        throw std::runtime_error("invalid JSON at byte " +
                                 std::to_string(position_) + ": " +
                                 std::string(message));
    }

    void skip_space() {
        while (position_ < input_.size()) {
            const char ch = input_[position_];
            if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') {
                return;
            }
            ++position_;
        }
    }

    void expect(const char wanted) {
        if (position_ >= input_.size() || input_[position_] != wanted) {
            fail(std::string("expected '") + wanted + "'");
        }
        ++position_;
    }

    [[nodiscard]] static int hexadecimal_value(const char ch) noexcept {
        if (ch >= '0' && ch <= '9') {
            return ch - '0';
        }
        if (ch >= 'a' && ch <= 'f') {
            return 10 + ch - 'a';
        }
        if (ch >= 'A' && ch <= 'F') {
            return 10 + ch - 'A';
        }
        return -1;
    }

    [[nodiscard]] std::uint32_t parse_hexadecimal_quad() {
        if (input_.size() - position_ < 4) {
            fail("truncated Unicode escape");
        }
        std::uint32_t value = 0;
        for (int index = 0; index < 4; ++index) {
            const int digit = hexadecimal_value(input_[position_++]);
            if (digit < 0) {
                fail("invalid Unicode escape");
            }
            value = value * 16U + static_cast<std::uint32_t>(digit);
        }
        return value;
    }

    static void append_utf8(std::string& output, const std::uint32_t codepoint) {
        if (codepoint <= 0x7fU) {
            output.push_back(static_cast<char>(codepoint));
        } else if (codepoint <= 0x7ffU) {
            output.push_back(static_cast<char>(0xc0U | (codepoint >> 6U)));
            output.push_back(static_cast<char>(0x80U | (codepoint & 0x3fU)));
        } else if (codepoint <= 0xffffU) {
            output.push_back(static_cast<char>(0xe0U | (codepoint >> 12U)));
            output.push_back(
                static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3fU)));
            output.push_back(static_cast<char>(0x80U | (codepoint & 0x3fU)));
        } else {
            output.push_back(static_cast<char>(0xf0U | (codepoint >> 18U)));
            output.push_back(
                static_cast<char>(0x80U | ((codepoint >> 12U) & 0x3fU)));
            output.push_back(
                static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3fU)));
            output.push_back(static_cast<char>(0x80U | (codepoint & 0x3fU)));
        }
    }

    [[nodiscard]] std::string parse_string() {
        expect('"');
        std::string result;
        while (position_ < input_.size()) {
            const unsigned char ch =
                static_cast<unsigned char>(input_[position_++]);
            if (ch == '"') {
                return result;
            }
            if (ch < 0x20U) {
                fail("unescaped control byte in string");
            }
            if (ch != '\\') {
                result.push_back(static_cast<char>(ch));
                continue;
            }
            if (position_ >= input_.size()) {
                fail("truncated escape");
            }
            const char escaped = input_[position_++];
            switch (escaped) {
                case '"':
                case '\\':
                case '/':
                    result.push_back(escaped);
                    break;
                case 'b':
                    result.push_back('\b');
                    break;
                case 'f':
                    result.push_back('\f');
                    break;
                case 'n':
                    result.push_back('\n');
                    break;
                case 'r':
                    result.push_back('\r');
                    break;
                case 't':
                    result.push_back('\t');
                    break;
                case 'u': {
                    std::uint32_t codepoint = parse_hexadecimal_quad();
                    if (codepoint >= 0xd800U && codepoint <= 0xdbffU) {
                        if (input_.size() - position_ < 6 ||
                            input_[position_] != '\\' ||
                            input_[position_ + 1] != 'u') {
                            fail("unpaired high surrogate");
                        }
                        position_ += 2;
                        const std::uint32_t low = parse_hexadecimal_quad();
                        if (low < 0xdc00U || low > 0xdfffU) {
                            fail("invalid low surrogate");
                        }
                        codepoint = 0x10000U +
                                    ((codepoint - 0xd800U) << 10U) +
                                    (low - 0xdc00U);
                    } else if (codepoint >= 0xdc00U && codepoint <= 0xdfffU) {
                        fail("unpaired low surrogate");
                    }
                    append_utf8(result, codepoint);
                    break;
                }
                default:
                    fail("unknown escape");
            }
        }
        fail("unterminated string");
    }

    [[nodiscard]] std::int64_t parse_integer() {
        const std::size_t start = position_;
        bool negative = false;
        if (position_ < input_.size() && input_[position_] == '-') {
            negative = true;
            ++position_;
        }
        if (position_ >= input_.size() || input_[position_] < '0' ||
            input_[position_] > '9') {
            fail("expected integer");
        }
        if (input_[position_] == '0' && position_ + 1 < input_.size() &&
            input_[position_ + 1] >= '0' && input_[position_ + 1] <= '9') {
            fail("integer has a leading zero");
        }
        std::uint64_t magnitude = 0;
        const std::uint64_t limit =
            negative
                ? static_cast<std::uint64_t>(
                      std::numeric_limits<std::int64_t>::max()) +
                      1ULL
                : static_cast<std::uint64_t>(
                      std::numeric_limits<std::int64_t>::max());
        while (position_ < input_.size() && input_[position_] >= '0' &&
               input_[position_] <= '9') {
            const auto digit =
                static_cast<std::uint64_t>(input_[position_] - '0');
            if (magnitude > (limit - digit) / 10ULL) {
                fail("integer is out of range");
            }
            magnitude = magnitude * 10ULL + digit;
            ++position_;
        }
        if (position_ == start || (negative && position_ == start + 1)) {
            fail("expected integer");
        }
        if (negative && magnitude == limit) {
            return std::numeric_limits<std::int64_t>::min();
        }
        const auto value = static_cast<std::int64_t>(magnitude);
        return negative ? -value : value;
    }

    [[nodiscard]] bool parse_boolean() {
        if (input_.substr(position_, 4) == "true") {
            position_ += 4;
            return true;
        }
        if (input_.substr(position_, 5) == "false") {
            position_ += 5;
            return false;
        }
        fail("expected boolean");
    }

    [[nodiscard]] std::map<std::string, std::string> parse_string_object() {
        std::map<std::string, std::string> result;
        expect('{');
        skip_space();
        if (position_ < input_.size() && input_[position_] == '}') {
            ++position_;
            return result;
        }
        while (true) {
            skip_space();
            if (position_ >= input_.size() || input_[position_] != '"') {
                fail("expected object key");
            }
            std::string key = parse_string();
            skip_space();
            expect(':');
            skip_space();
            if (position_ >= input_.size() || input_[position_] != '"') {
                fail("bookmark field value must be a string");
            }
            std::string value = parse_string();
            if (!result.emplace(std::move(key), std::move(value)).second) {
                fail("duplicate object key");
            }
            skip_space();
            if (position_ < input_.size() && input_[position_] == '}') {
                ++position_;
                return result;
            }
            expect(',');
        }
    }

    [[nodiscard]] JsonValue parse_value() {
        JsonValue result;
        if (position_ >= input_.size()) {
            fail("expected value");
        }
        if (input_[position_] == '"') {
            result.kind = JsonValue::Kind::string;
            result.text = parse_string();
        } else if (input_[position_] == '{') {
            result.kind = JsonValue::Kind::string_object;
            result.object = parse_string_object();
        } else if (input_[position_] == 't' || input_[position_] == 'f') {
            result.kind = JsonValue::Kind::boolean;
            result.boolean = parse_boolean();
        } else {
            result.kind = JsonValue::Kind::integer;
            result.integer = parse_integer();
        }
        return result;
    }

    [[nodiscard]] JsonObject parse_object() {
        JsonObject result;
        expect('{');
        skip_space();
        if (position_ < input_.size() && input_[position_] == '}') {
            ++position_;
            return result;
        }
        while (true) {
            skip_space();
            if (position_ >= input_.size() || input_[position_] != '"') {
                fail("expected object key");
            }
            std::string key = parse_string();
            skip_space();
            expect(':');
            skip_space();
            JsonValue value = parse_value();
            if (!result.emplace(std::move(key), std::move(value)).second) {
                fail("duplicate object key");
            }
            skip_space();
            if (position_ < input_.size() && input_[position_] == '}') {
                ++position_;
                return result;
            }
            expect(',');
        }
    }
};

void require_keys(const JsonObject& object,
                  const std::initializer_list<std::string_view> keys) {
    if (object.size() != keys.size()) {
        throw std::runtime_error("learner event has an unexpected field set");
    }
    for (const std::string_view key : keys) {
        if (object.find(std::string(key)) == object.end()) {
            throw std::runtime_error("learner event is missing field " +
                                     std::string(key));
        }
    }
}

[[nodiscard]] const JsonValue& field(const JsonObject& object,
                                     const std::string_view name,
                                     const JsonValue::Kind kind) {
    const auto found = object.find(std::string(name));
    if (found == object.end()) {
        throw std::runtime_error("learner event is missing field " +
                                 std::string(name));
    }
    if (found->second.kind != kind) {
        throw std::runtime_error("learner event field " + std::string(name) +
                                 " has the wrong type");
    }
    return found->second;
}

[[nodiscard]] std::string string_field(const JsonObject& object,
                                       const std::string_view name) {
    return field(object, name, JsonValue::Kind::string).text;
}

[[nodiscard]] std::int64_t integer_field(const JsonObject& object,
                                         const std::string_view name) {
    return field(object, name, JsonValue::Kind::integer).integer;
}

[[nodiscard]] bool boolean_field(const JsonObject& object,
                                 const std::string_view name) {
    return field(object, name, JsonValue::Kind::boolean).boolean;
}

[[nodiscard]] std::map<std::string, std::string> string_object_field(
    const JsonObject& object,
    const std::string_view name) {
    return field(object, name, JsonValue::Kind::string_object).object;
}

[[nodiscard]] std::uint64_t unsigned_field(const JsonObject& object,
                                           const std::string_view name) {
    const std::int64_t value = integer_field(object, name);
    if (value < 0) {
        throw std::runtime_error("learner event field " + std::string(name) +
                                 " cannot be negative");
    }
    return static_cast<std::uint64_t>(value);
}

[[nodiscard]] std::optional<unsigned> confidence_field(
    const JsonObject& object) {
    const std::int64_t value = integer_field(object, "confidence");
    if (value == -1) {
        return std::nullopt;
    }
    if (value < 0 || value > 100) {
        throw std::runtime_error(
            "learner event confidence must be -1 or between 0 and 100");
    }
    return static_cast<unsigned>(value);
}

[[nodiscard]] EvidenceKind evidence_field(const JsonObject& object) {
    const std::string name = string_field(object, "evidence");
    const auto value = parse_evidence_kind(name);
    if (!value.has_value() || evidence_kind_name(*value) != name) {
        throw std::runtime_error("learner event has an unknown evidence kind");
    }
    return *value;
}

[[nodiscard]] TransferDistance transfer_field(const JsonObject& object) {
    const std::string name = string_field(object, "transfer");
    const auto value = parse_transfer_distance(name);
    if (!value.has_value() || transfer_distance_name(*value) != name) {
        throw std::runtime_error(
            "learner event has an unknown transfer distance");
    }
    return *value;
}

[[nodiscard]] Ability ability_field(const JsonObject& object) {
    const std::string name = string_field(object, "ability");
    const auto value = parse_ability(name);
    if (!value.has_value() || ability_name(*value) != name) {
        throw std::runtime_error("learner event has an unknown ability");
    }
    return *value;
}

[[nodiscard]] std::string event_prefix(const std::uint64_t sequence,
                                       const std::int64_t at_unix,
                                       const std::string_view kind) {
    std::ostringstream output;
    output << "{\"v\":4,\"seq\":" << sequence << ",\"at\":" << at_unix
           << ",\"kind\":" << json_string(kind);
    return output.str();
}

[[nodiscard]] std::string attempt_record(const std::uint64_t sequence,
                                         const Attempt& attempt) {
    std::ostringstream output;
    output << event_prefix(sequence, attempt.at_unix, "attempt")
           << ",\"lesson\":" << json_string(attempt.lesson)
           << ",\"checkpoint\":" << json_string(attempt.checkpoint)
           << ",\"content_revision\":"
           << json_string(attempt.content_revision)
           << ",\"skill\":" << json_string(attempt.skill)
           << ",\"evidence\":" << json_string(evidence_kind_name(attempt.evidence))
           << ",\"transfer\":"
           << json_string(transfer_distance_name(attempt.transfer))
           << ",\"response\":" << json_string(attempt.response)
           << ",\"success\":" << (attempt.success ? "true" : "false")
           << ",\"hints\":" << attempt.hints
           << ",\"retry_assisted\":"
           << (attempt.retry_assisted ? "true" : "false")
           << ",\"timed_out\":" << (attempt.timed_out ? "true" : "false")
           << ",\"elapsed_ms\":" << attempt.elapsed_milliseconds
           << ",\"confidence\":";
    if (attempt.confidence.has_value()) {
        output << *attempt.confidence;
    } else {
        output << -1;
    }
    output << "}\n";
    return output.str();
}

[[nodiscard]] std::string trace_record(const std::uint64_t sequence,
                                       const DecisionTrace& trace) {
    std::ostringstream output;
    output << event_prefix(sequence, trace.at_unix, "trace")
           << ",\"trace_kind\":" << json_string(trace.kind)
           << ",\"lesson\":" << json_string(trace.lesson)
           << ",\"checkpoint\":" << json_string(trace.checkpoint)
           << ",\"content_revision\":"
           << json_string(trace.content_revision)
           << ",\"skill\":" << json_string(trace.skill)
           << ",\"evidence\":" << json_string(evidence_kind_name(trace.evidence))
           << ",\"transfer\":"
           << json_string(transfer_distance_name(trace.transfer))
           << ",\"response\":" << json_string(trace.response)
           << ",\"hints\":" << trace.hints
           << ",\"elapsed_ms\":" << trace.elapsed_milliseconds
           << ",\"confidence\":";
    if (trace.confidence.has_value()) {
        output << *trace.confidence;
    } else {
        output << -1;
    }
    output << "}\n";
    return output.str();
}

void write_all(const int descriptor, const std::string_view data) {
    std::size_t written = 0;
    while (written < data.size()) {
        const auto count = ::write(descriptor, data.data() + written,
                                   data.size() - written);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw std::system_error(errno, std::generic_category(), "write");
        }
        if (count == 0) {
            throw std::runtime_error("write made no progress");
        }
        written += static_cast<std::size_t>(count);
    }
}

void sync_descriptor(const int descriptor) {
    while (::fsync(descriptor) != 0) {
        if (errno != EINTR) {
            throw std::system_error(errno, std::generic_category(), "fsync");
        }
    }
}

void close_descriptor(const int descriptor) noexcept {
    static_cast<void>(::close(descriptor));
}

[[nodiscard]] int open_flags_without_following() noexcept;

void sync_parent_directory(const std::filesystem::path& path) {
    const auto parent = path.parent_path().empty() ? std::filesystem::path{"."}
                                                   : path.parent_path();
    // The state path may deliberately live below a symlinked directory (for
    // example, /tmp on macOS).  O_NOFOLLOW belongs on the event and temporary
    // files themselves, not on this best-effort directory durability handle.
    const int descriptor = ::open(parent.c_str(), O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) {
        throw std::system_error(errno, std::generic_category(),
                                "open learner state directory");
    }
    while (::fsync(descriptor) != 0) {
        if (errno == EINTR) {
            continue;
        }
        if (errno == EINVAL || errno == ENOTSUP) {
            close_descriptor(descriptor);
            return;
        }
        const int error = errno;
        close_descriptor(descriptor);
        throw std::system_error(error, std::generic_category(),
                                "sync learner state directory");
    }
    close_descriptor(descriptor);
}

[[nodiscard]] int open_flags_without_following() noexcept {
#ifdef O_NOFOLLOW
    return O_NOFOLLOW;
#else
    return 0;
#endif
}

void atomic_write(const std::filesystem::path& path,
                  const std::string_view content) {
    const auto parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }

    static std::atomic<std::uint64_t> nonce{0};
    int descriptor = -1;
    std::filesystem::path temporary;
    for (int attempt = 0; attempt < 64 && descriptor < 0; ++attempt) {
        temporary = path;
        temporary += ".tmp." + std::to_string(static_cast<long long>(::getpid())) +
                     "." + std::to_string(nonce.fetch_add(1));
        descriptor = ::open(temporary.c_str(),
                            O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC |
                                open_flags_without_following(),
                            S_IRUSR | S_IWUSR);
        if (descriptor < 0 && errno != EEXIST) {
            throw std::system_error(errno, std::generic_category(),
                                    "open projection temporary file");
        }
    }
    if (descriptor < 0) {
        throw std::runtime_error("cannot create a unique projection temporary file");
    }

    try {
        write_all(descriptor, content);
        sync_descriptor(descriptor);
        close_descriptor(descriptor);
        descriptor = -1;
        if (::rename(temporary.c_str(), path.c_str()) != 0) {
            throw std::system_error(errno, std::generic_category(),
                                    "rename learner projection");
        }
        sync_parent_directory(path);
    } catch (...) {
        if (descriptor >= 0) {
            static_cast<void>(::close(descriptor));
        }
        static_cast<void>(::unlink(temporary.c_str()));
        throw;
    }
}

[[nodiscard]] std::string read_locked_event_file(const int descriptor) {
    if (::lseek(descriptor, 0, SEEK_SET) < 0) {
        throw std::system_error(errno, std::generic_category(), "seek learner log");
    }
    std::string result;
    std::array<char, 16U * 1'024U> buffer{};
    while (true) {
        const auto count = ::read(descriptor, buffer.data(), buffer.size());
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw std::system_error(errno, std::generic_category(),
                                    "read learner log");
        }
        if (count == 0) {
            return result;
        }
        result.append(buffer.data(), static_cast<std::size_t>(count));
        if (result.size() > maximum_event_log_size) {
            throw std::runtime_error(
                "learner event log exceeds 256 MiB limit");
        }
    }
}

void validate_event_file_status(const struct stat& status) {
    if (!S_ISREG(status.st_mode)) {
        throw std::runtime_error("learner event log is not a regular file");
    }
    if (status.st_nlink != 1) {
        throw std::runtime_error("learner event log must not be hard-linked");
    }
}

}  // namespace

double EvidenceState::strength() const noexcept {
    return static_cast<double>(strength_per_mille) /
           static_cast<double>(full_strength);
}

std::optional<double> EvidenceState::average_confidence() const noexcept {
    if (confidence_samples == 0) {
        return std::nullopt;
    }
    return static_cast<double>(confidence_total) /
           static_cast<double>(confidence_samples);
}

const EvidenceState& SkillState::dimension(const EvidenceKind kind) const noexcept {
    return dimensions[evidence_index(kind)];
}

EvidenceState& SkillState::dimension(const EvidenceKind kind) noexcept {
    return dimensions[evidence_index(kind)];
}

EvidenceKind SkillState::weakest_dimension() const noexcept {
    std::size_t weakest = 0;
    for (std::size_t index = 1; index < dimensions.size(); ++index) {
        if (dimensions[index].strength_per_mille <
            dimensions[weakest].strength_per_mille) {
            weakest = index;
        }
    }
    return evidence_at(weakest);
}

double SkillState::overall_score() const noexcept {
    std::uint64_t total = 0;
    for (const auto& state : dimensions) {
        total += state.strength_per_mille;
    }
    return static_cast<double>(total) /
           static_cast<double>(dimensions.size() * full_strength);
}

LearnerModel::LearnerModel(std::filesystem::path projection_path, Clock clock)
    : projection_path_(std::move(projection_path)), clock_(std::move(clock)) {
    validate_text(projection_path_.string(), "learner state path", true);
    if (!clock_) {
        clock_ = [] {
            return std::chrono::duration_cast<std::chrono::seconds>(
                       std::chrono::system_clock::now().time_since_epoch())
                .count();
        };
    }
    if (!projection_path_.empty()) {
        events_path_ = projection_path_;
        events_path_ += ".events.jsonl";
        const bool had_projection = std::filesystem::exists(projection_path_);
        const bool had_events = std::filesystem::exists(events_path_);
        load_events();
        const auto parent = projection_path_.parent_path().empty()
                                ? std::filesystem::path{"."}
                                : projection_path_.parent_path();
        const bool parent_writable = ::access(parent.c_str(), W_OK) == 0;
        const bool projection_writable =
            !had_projection || ::access(projection_path_.c_str(), W_OK) == 0;
        if ((had_projection || had_events) && parent_writable &&
            projection_writable) {
            save_projection();
        }
    }
}

std::int64_t LearnerModel::now_unix() const {
    const std::int64_t value = clock_();
    if (value < 0) {
        throw std::runtime_error("learner clock returned a negative time");
    }
    return value;
}

void LearnerModel::record_attempt(Attempt attempt) {
    attempt = normalise_attempt(std::move(attempt), now_unix(), true);
    if (next_sequence_ >
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        throw std::overflow_error("learner event sequence is exhausted");
    }
    const std::string record = attempt_record(next_sequence_, attempt);
    append_record(record);
    apply_attempt(attempt);
    ++next_sequence_;
    save_projection();
}

void LearnerModel::record_trace(DecisionTrace trace) {
    trace = normalise_trace(std::move(trace), now_unix(), true);
    if (next_sequence_ >
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        throw std::overflow_error("learner event sequence is exhausted");
    }
    const std::string record = trace_record(next_sequence_, trace);
    append_record(record);
    apply_trace(trace);
    ++next_sequence_;
    save_projection();
}

void LearnerModel::record_remember(const std::string_view lesson,
                                   const std::string_view checkpoint,
                                   const std::string_view skill_name,
                                   const std::string_view content_revision) {
    DecisionTrace trace;
    trace.kind = "remember";
    trace.lesson = std::string(lesson);
    trace.checkpoint = std::string(checkpoint);
    trace.content_revision = std::string(content_revision);
    trace.skill = std::string(skill_name);
    trace.evidence = EvidenceKind::retention;
    trace.response = "saved";
    record_trace(std::move(trace));
}

void LearnerModel::set_ability(const Ability ability) {
    if (ability_profile_.revision != 0 && ability_profile_.ability == ability) {
        return;
    }
    if (next_sequence_ >
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        throw std::overflow_error("learner event sequence is exhausted");
    }
    const std::int64_t at_unix = now_unix();
    std::ostringstream output;
    output << event_prefix(next_sequence_, at_unix, "ability")
           << ",\"ability\":" << json_string(ability_name(ability)) << "}\n";
    const std::string record = output.str();
    append_record(record);
    ability_profile_.ability = ability;
    ability_profile_.revision =
        saturated_add(ability_profile_.revision, std::uint64_t{1});
    ability_profile_.updated_unix = at_unix;
    ++next_sequence_;
    save_projection();
}

const AbilityProfile& LearnerModel::ability_profile() const noexcept {
    return ability_profile_;
}

void LearnerModel::save_bookmark(SessionBookmark bookmark_value) {
    bookmark_value =
        normalise_bookmark(std::move(bookmark_value), now_unix(), true);
    if (next_sequence_ >
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        throw std::overflow_error("learner event sequence is exhausted");
    }
    std::ostringstream output;
    output << event_prefix(next_sequence_, bookmark_value.at_unix, "bookmark")
           << ",\"name\":" << json_string(bookmark_value.name)
           << ",\"fields\":{";
    bool first = true;
    for (const auto& [key, value] : bookmark_value.values) {
        if (!first) {
            output << ',';
        }
        first = false;
        output << json_string(key) << ':' << json_string(value);
    }
    output << "}}\n";
    const std::string record = output.str();
    append_record(record);
    bookmarks_[bookmark_value.name] = std::move(bookmark_value);
    ++next_sequence_;
    save_projection();
}

void LearnerModel::clear_bookmark(const std::string_view name) {
    validate_identifier(name, "bookmark name");
    if (bookmarks_.find(std::string(name)) == bookmarks_.end()) {
        return;
    }
    if (next_sequence_ >
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        throw std::overflow_error("learner event sequence is exhausted");
    }
    const std::int64_t at_unix = now_unix();
    std::ostringstream output;
    output << event_prefix(next_sequence_, at_unix, "bookmark-clear")
           << ",\"name\":" << json_string(name) << "}\n";
    const std::string record = output.str();
    append_record(record);
    bookmarks_.erase(std::string(name));
    ++next_sequence_;
    save_projection();
}

std::optional<SessionBookmark> LearnerModel::bookmark(
    const std::string_view name) const {
    const auto found = bookmarks_.find(std::string(name));
    if (found == bookmarks_.end()) {
        return std::nullopt;
    }
    return found->second;
}

const std::map<std::string, SessionBookmark>& LearnerModel::bookmarks()
    const noexcept {
    return bookmarks_;
}

const SkillState* LearnerModel::skill(const std::string_view name) const noexcept {
    const auto found = skills_.find(std::string(name));
    return found == skills_.end() ? nullptr : &found->second;
}

const std::map<std::string, SkillState>& LearnerModel::skills() const noexcept {
    return skills_;
}

double LearnerModel::overall_score(const std::string_view skill_name) const
    noexcept {
    const auto* found = skill(skill_name);
    return found == nullptr ? 0.0 : found->overall_score();
}

double LearnerModel::strength(const std::string_view skill_name,
                              const EvidenceKind evidence) const noexcept {
    const auto* found = skill(skill_name);
    return found == nullptr ? 0.0 : found->dimension(evidence).strength();
}

const std::vector<Attempt>& LearnerModel::attempts() const noexcept {
    return attempts_;
}

const std::vector<DecisionTrace>& LearnerModel::decision_traces() const noexcept {
    return decision_traces_;
}

std::vector<ReviewItem> LearnerModel::review_queue() const {
    return review_queue(now_unix());
}

std::vector<ReviewItem> LearnerModel::review_queue(
    const std::int64_t at_unix) const {
    if (at_unix < 0) {
        throw std::invalid_argument("review time cannot be negative");
    }
    std::vector<ReviewItem> result;
    result.reserve(skills_.size());
    for (const auto& [name, state] : skills_) {
        ReviewItem item;
        item.skill = name;
        item.weakest = state.weakest_dimension();
        item.weakest_strength_per_mille =
            state.dimension(item.weakest).strength_per_mille;
        item.overall_score_per_mille = static_cast<std::uint16_t>(
            std::lround(state.overall_score() * full_strength));
        item.due_unix = state.review.due_unix;
        item.due = item.due_unix == 0 || item.due_unix <= at_unix;
        result.push_back(std::move(item));
    }
    std::sort(result.begin(), result.end(), [](const ReviewItem& left,
                                               const ReviewItem& right) {
        if (left.due != right.due) {
            return left.due;
        }
        if (left.due_unix != right.due_unix) {
            return left.due_unix < right.due_unix;
        }
        if (left.weakest_strength_per_mille !=
            right.weakest_strength_per_mille) {
            return left.weakest_strength_per_mille <
                   right.weakest_strength_per_mille;
        }
        if (left.overall_score_per_mille != right.overall_score_per_mille) {
            return left.overall_score_per_mille < right.overall_score_per_mille;
        }
        return left.skill < right.skill;
    });
    return result;
}

std::vector<ReviewItem> LearnerModel::due_reviews() const {
    return due_reviews(now_unix());
}

std::vector<ReviewItem> LearnerModel::due_reviews(
    const std::int64_t at_unix) const {
    auto result = review_queue(at_unix);
    result.erase(std::remove_if(result.begin(), result.end(),
                                [](const ReviewItem& item) { return !item.due; }),
                 result.end());
    return result;
}

std::vector<ReviewItem> LearnerModel::weak_skills() const {
    auto result = review_queue(0);
    std::sort(result.begin(), result.end(), [](const ReviewItem& left,
                                               const ReviewItem& right) {
        if (left.overall_score_per_mille != right.overall_score_per_mille) {
            return left.overall_score_per_mille < right.overall_score_per_mille;
        }
        if (left.weakest_strength_per_mille !=
            right.weakest_strength_per_mille) {
            return left.weakest_strength_per_mille <
                   right.weakest_strength_per_mille;
        }
        return left.skill < right.skill;
    });
    return result;
}

std::string LearnerModel::due_description(const ReviewMetadata& review) const {
    return due_description(review, now_unix());
}

std::string LearnerModel::due_description(const ReviewMetadata& review,
                                          const std::int64_t at_unix) const {
    if (at_unix < 0) {
        throw std::invalid_argument("review time cannot be negative");
    }
    if (review.due_unix == 0) {
        return "new";
    }
    if (review.due_unix <= at_unix) {
        return "due";
    }
    const auto seconds = static_cast<std::uint64_t>(review.due_unix) -
                         static_cast<std::uint64_t>(at_unix);
    const auto hours = (seconds + 3'599ULL) / 3'600ULL;
    if (hours < 24ULL) {
        return "in " + std::to_string(hours) + "h";
    }
    const auto days = (hours + 23ULL) / 24ULL;
    return "in " + std::to_string(days) + "d";
}

const std::filesystem::path& LearnerModel::projection_path() const noexcept {
    return projection_path_;
}

const std::filesystem::path& LearnerModel::events_path() const noexcept {
    return events_path_;
}

void LearnerModel::rebuild_projection() const {
    save_projection();
}

void LearnerModel::apply_attempt(const Attempt& attempt) {
    attempts_.push_back(attempt);
    auto& skill_state = skills_[attempt.skill];
    auto& evidence_state = skill_state.dimension(attempt.evidence);
    evidence_state.attempts =
        saturated_add(evidence_state.attempts, std::uint64_t{1});
    evidence_state.total_elapsed_milliseconds = saturated_add(
        evidence_state.total_elapsed_milliseconds, attempt.elapsed_milliseconds);
    evidence_state.last_attempt_unix = attempt.at_unix;

    if (attempt.confidence.has_value()) {
        evidence_state.confidence_total = saturated_add(
            evidence_state.confidence_total,
            static_cast<std::uint64_t>(*attempt.confidence));
        evidence_state.confidence_samples =
            saturated_add(evidence_state.confidence_samples, std::uint64_t{1});
        if (!attempt.success && *attempt.confidence >= 75U) {
            evidence_state.overconfident_failures = saturated_add(
                evidence_state.overconfident_failures, std::uint64_t{1});
        }
    }

    if (attempt.success) {
        evidence_state.successes =
            saturated_add(evidence_state.successes, std::uint64_t{1});
        evidence_state.streak =
            saturated_add(evidence_state.streak, std::uint32_t{1});
        if (attempt.hints > 0) {
            evidence_state.hinted_successes = saturated_add(
                evidence_state.hinted_successes, std::uint64_t{1});
        }
        unsigned gain = attempt.evidence == EvidenceKind::retention
                            ? 260U
                            : (attempt.evidence == EvidenceKind::transfer ? 220U
                                                                          : 180U);
        switch (attempt.transfer) {
            case TransferDistance::source:
                break;
            case TransferDistance::near:
                gain += 20U;
                break;
            case TransferDistance::far:
                gain += 50U;
                break;
        }
        if (attempt.confidence.has_value()) {
            const unsigned confidence_factor =
                80U + (*attempt.confidence * 40U) / 100U;
            gain = (gain * confidence_factor) / 100U;
        }
        std::uint64_t assistance_penalty = attempt.hints * 30ULL;
        assistance_penalty += attempt.retry_assisted ? 30ULL : 0ULL;
        assistance_penalty += attempt.timed_out ? 40ULL : 0ULL;
        const auto penalty = static_cast<unsigned>(
            std::min<std::uint64_t>(assistance_penalty, gain - 40U));
        gain -= penalty;
        const auto remaining = static_cast<unsigned>(
            full_strength - evidence_state.strength_per_mille);
        const auto increase = std::max(1U, (remaining * gain + 999U) / 1'000U);
        evidence_state.strength_per_mille = static_cast<std::uint16_t>(
            std::min<unsigned>(full_strength,
                               evidence_state.strength_per_mille + increase));
    } else {
        evidence_state.streak = 0;
        const std::uint16_t loss =
            attempt.confidence.has_value() && *attempt.confidence >= 75U
                ? 180U
                : 120U;
        evidence_state.strength_per_mille =
            evidence_state.strength_per_mille > loss
                ? static_cast<std::uint16_t>(
                      evidence_state.strength_per_mille - loss)
                : 0;
    }
    refresh_review(skill_state, attempt);
}

void LearnerModel::apply_trace(const DecisionTrace& trace) {
    decision_traces_.push_back(trace);
}

void LearnerModel::refresh_review(SkillState& state, const Attempt& attempt) {
    if (!attempt.success) {
        state.review.interval_days = 1;
        state.review.due_unix = due_time(attempt.at_unix, 1);
        return;
    }

    const bool assisted = attempt.hints != 0 || attempt.retry_assisted ||
                          attempt.timed_out;
    if (attempt.evidence != EvidenceKind::retention) {
        if (state.review.due_unix == 0) {
            state.review.interval_days = assisted ? 1U : 3U;
            state.review.due_unix =
                due_time(attempt.at_unix, state.review.interval_days);
        }
        return;
    }

    if (state.review.due_unix != 0 &&
        attempt.at_unix < state.review.due_unix) {
        return;
    }
    state.review.reviews =
        saturated_add(state.review.reviews, std::uint64_t{1});
    state.review.last_review_unix = attempt.at_unix;
    const std::uint32_t initial = assisted ? 3U : 7U;
    if (state.review.interval_days == 0) {
        state.review.interval_days = initial;
    } else {
        state.review.interval_days = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(
                maximum_interval_days,
                static_cast<std::uint64_t>(state.review.interval_days) * 2ULL));
    }
    state.review.due_unix =
        due_time(attempt.at_unix, state.review.interval_days);
}

void LearnerModel::append_record(const std::string_view record) {
    if (projection_path_.empty()) {
        return;
    }
    if (record.empty() || record.back() != '\n' ||
        record.size() > maximum_event_size) {
        throw std::runtime_error("learner event is not a bounded JSONL record");
    }
    const auto parent = events_path_.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }

    const int descriptor =
        ::open(events_path_.c_str(),
               O_RDWR | O_APPEND | O_CREAT | O_CLOEXEC |
                   open_flags_without_following(),
               S_IRUSR | S_IWUSR);
    if (descriptor < 0) {
        throw std::system_error(errno, std::generic_category(),
                                "open learner event log");
    }
    try {
        if (::flock(descriptor, LOCK_EX) != 0) {
            throw std::system_error(errno, std::generic_category(),
                                    "lock learner event log");
        }
        struct stat status {};
        if (::fstat(descriptor, &status) != 0) {
            throw std::system_error(errno, std::generic_category(),
                                    "inspect learner event log");
        }
        validate_event_file_status(status);
        if (status.st_size < 0 ||
            static_cast<std::uintmax_t>(status.st_size) != event_bytes_) {
            throw std::runtime_error(
                "learner event log changed; reopen it before recording");
        }
        if (static_cast<std::uintmax_t>(status.st_size) >
                maximum_event_log_size - record.size()) {
            throw std::runtime_error(
                "learner event log exceeds 256 MiB limit");
        }
        write_all(descriptor, record);
        sync_descriptor(descriptor);
        static_cast<void>(::flock(descriptor, LOCK_UN));
        close_descriptor(descriptor);
    } catch (...) {
        static_cast<void>(::flock(descriptor, LOCK_UN));
        static_cast<void>(::close(descriptor));
        throw;
    }
    sync_parent_directory(events_path_);
    event_bytes_ = saturated_add(event_bytes_,
                                 static_cast<std::uintmax_t>(record.size()));
}

void LearnerModel::load_events() {
    const int descriptor =
        ::open(events_path_.c_str(),
               O_RDONLY | O_CLOEXEC | open_flags_without_following());
    if (descriptor < 0) {
        if (errno == ENOENT) {
            return;
        }
        throw std::system_error(errno, std::generic_category(),
                                "open learner event log");
    }

    std::string content;
    try {
        if (::flock(descriptor, LOCK_SH) != 0) {
            throw std::system_error(errno, std::generic_category(),
                                    "lock learner event log");
        }
        struct stat status {};
        if (::fstat(descriptor, &status) != 0) {
            throw std::system_error(errno, std::generic_category(),
                                    "inspect learner event log");
        }
        validate_event_file_status(status);
        if (status.st_size < 0 ||
            static_cast<std::uintmax_t>(status.st_size) >
                maximum_event_log_size) {
            throw std::runtime_error(
                "learner event log exceeds 256 MiB limit");
        }
        content = read_locked_event_file(descriptor);
        static_cast<void>(::flock(descriptor, LOCK_UN));
        close_descriptor(descriptor);
    } catch (...) {
        static_cast<void>(::flock(descriptor, LOCK_UN));
        static_cast<void>(::close(descriptor));
        throw;
    }

    const std::size_t complete_size =
        content.empty() ? 0 : content.rfind('\n') == std::string::npos
                                  ? 0
                                  : content.rfind('\n') + 1;
    event_bytes_ = complete_size;
    if (complete_size < content.size()) {
        const int repair =
            ::open(events_path_.c_str(),
                   O_RDWR | O_CLOEXEC | open_flags_without_following());
        if (repair >= 0) {
            try {
                if (::flock(repair, LOCK_EX) != 0) {
                    throw std::system_error(errno, std::generic_category(),
                                            "lock learner event log for repair");
                }
                struct stat status {};
                if (::fstat(repair, &status) != 0) {
                    throw std::system_error(errno, std::generic_category(),
                                            "inspect learner event log for repair");
                }
                validate_event_file_status(status);
                auto current = read_locked_event_file(repair);
                const std::size_t current_complete =
                    current.empty() ? 0
                                    : current.rfind('\n') == std::string::npos
                                          ? 0
                                          : current.rfind('\n') + 1;
                if (current_complete < current.size()) {
                    if (::ftruncate(repair,
                                    static_cast<off_t>(current_complete)) != 0) {
                        throw std::system_error(
                            errno, std::generic_category(),
                            "trim incomplete learner event");
                    }
                    sync_descriptor(repair);
                    current.resize(current_complete);
                }
                content = std::move(current);
                event_bytes_ = content.size();
                static_cast<void>(::flock(repair, LOCK_UN));
                close_descriptor(repair);
            } catch (...) {
                static_cast<void>(::flock(repair, LOCK_UN));
                static_cast<void>(::close(repair));
                throw;
            }
        } else if (errno == EACCES || errno == EROFS) {
            content.resize(complete_size);
        } else {
            throw std::system_error(errno, std::generic_category(),
                                    "open learner event log for repair");
        }
    }

    std::size_t line_number = 0;
    std::size_t start = 0;
    while (start < content.size()) {
        const std::size_t end = content.find('\n', start);
        const std::string_view line =
            std::string_view(content).substr(start, end - start);
        ++line_number;
        if (line.empty() || line.size() > maximum_event_size) {
            throw std::runtime_error(events_path_.string() + ":" +
                                     std::to_string(line_number) +
                                     ": invalid learner event length");
        }

        try {
            const JsonObject object = JsonParser(line).parse();
            const std::int64_t event_version = integer_field(object, "v");
            if (event_version != 2 && event_version != 3 &&
                event_version != 4) {
                throw std::runtime_error("unsupported learner event version");
            }
            const std::uint64_t sequence = unsigned_field(object, "seq");
            if (sequence != next_sequence_) {
                throw std::runtime_error(
                    "learner event sequence is not contiguous");
            }
            const std::int64_t at_unix = integer_field(object, "at");
            if (at_unix < 0) {
                throw std::runtime_error("learner event time cannot be negative");
            }
            const std::string kind = string_field(object, "kind");

            if (kind == "attempt") {
                if (event_version == 2) {
                    require_keys(object,
                                 {"v", "seq", "at", "kind", "lesson",
                                  "checkpoint", "skill", "evidence", "transfer",
                                  "response", "success", "hints", "elapsed_ms",
                                  "confidence"});
                } else if (event_version == 3) {
                    require_keys(object,
                                 {"v", "seq", "at", "kind", "lesson",
                                  "checkpoint", "content_revision", "skill",
                                  "evidence", "transfer", "response", "success",
                                  "hints", "elapsed_ms", "confidence"});
                } else {
                    require_keys(object,
                                 {"v", "seq", "at", "kind", "lesson",
                                  "checkpoint", "content_revision", "skill",
                                  "evidence", "transfer", "response", "success",
                                  "hints", "retry_assisted", "timed_out",
                                  "elapsed_ms", "confidence"});
                }
                Attempt attempt;
                attempt.at_unix = at_unix;
                attempt.lesson = string_field(object, "lesson");
                attempt.checkpoint = string_field(object, "checkpoint");
                attempt.content_revision =
                    event_version == 2
                        ? "legacy-v2"
                        : string_field(object, "content_revision");
                attempt.skill = string_field(object, "skill");
                attempt.evidence = evidence_field(object);
                attempt.transfer = transfer_field(object);
                attempt.response = string_field(object, "response");
                attempt.success = boolean_field(object, "success");
                attempt.hints = unsigned_field(object, "hints");
                if (event_version >= 4) {
                    attempt.retry_assisted =
                        boolean_field(object, "retry_assisted");
                    attempt.timed_out = boolean_field(object, "timed_out");
                }
                attempt.elapsed_milliseconds = unsigned_field(object, "elapsed_ms");
                attempt.confidence = confidence_field(object);
                attempt = normalise_attempt(std::move(attempt), 0, false);
                apply_attempt(attempt);
            } else if (kind == "trace") {
                if (event_version == 2) {
                    require_keys(object,
                                 {"v", "seq", "at", "kind", "trace_kind",
                                  "lesson", "checkpoint", "skill", "evidence",
                                  "transfer", "response", "hints", "elapsed_ms",
                                  "confidence"});
                } else {
                    require_keys(object,
                                 {"v", "seq", "at", "kind", "trace_kind",
                                  "lesson", "checkpoint", "content_revision",
                                  "skill", "evidence", "transfer", "response",
                                  "hints", "elapsed_ms", "confidence"});
                }
                DecisionTrace trace;
                trace.at_unix = at_unix;
                trace.kind = string_field(object, "trace_kind");
                trace.lesson = string_field(object, "lesson");
                trace.checkpoint = string_field(object, "checkpoint");
                trace.content_revision =
                    event_version == 2
                        ? "legacy-v2"
                        : string_field(object, "content_revision");
                trace.skill = string_field(object, "skill");
                trace.evidence = evidence_field(object);
                trace.transfer = transfer_field(object);
                trace.response = string_field(object, "response");
                trace.hints = unsigned_field(object, "hints");
                trace.elapsed_milliseconds = unsigned_field(object, "elapsed_ms");
                trace.confidence = confidence_field(object);
                trace = normalise_trace(std::move(trace), 0, false);
                apply_trace(trace);
            } else if (kind == "ability") {
                require_keys(object,
                             {"v", "seq", "at", "kind", "ability"});
                ability_profile_.ability = ability_field(object);
                ability_profile_.revision = saturated_add(
                    ability_profile_.revision, std::uint64_t{1});
                ability_profile_.updated_unix = at_unix;
            } else if (kind == "bookmark") {
                require_keys(object,
                             {"v", "seq", "at", "kind", "name", "fields"});
                SessionBookmark bookmark_value;
                bookmark_value.at_unix = at_unix;
                bookmark_value.name = string_field(object, "name");
                bookmark_value.values = string_object_field(object, "fields");
                bookmark_value =
                    normalise_bookmark(std::move(bookmark_value), 0, false);
                bookmarks_[bookmark_value.name] = std::move(bookmark_value);
            } else if (kind == "bookmark-clear") {
                require_keys(object, {"v", "seq", "at", "kind", "name"});
                const std::string name = string_field(object, "name");
                validate_identifier(name, "bookmark name");
                bookmarks_.erase(name);
            } else {
                throw std::runtime_error("unknown learner event kind");
            }

            ++next_sequence_;
        } catch (const std::exception& error) {
            throw std::runtime_error(events_path_.string() + ":" +
                                     std::to_string(line_number) + ": " +
                                     error.what());
        }
        start = end + 1;
    }
}

void LearnerModel::save_projection() const {
    if (projection_path_.empty()) {
        return;
    }
    std::ostringstream output;
    output << "# rook learner projection v3\n";
    output << "ability\t" << ability_name(ability_profile_.ability) << '\t'
           << ability_profile_.revision << '\t' << ability_profile_.updated_unix
           << '\n';
    output << "history\tattempts\t" << attempts_.size() << "\ttraces\t"
           << decision_traces_.size() << '\n';
    output << "# skill\toverall_per_mille\treviews\tinterval_days\tlast_review\tdue\n";
    output << "# evidence\tskill\tdimension\tattempts\tsuccesses\thinted\tstreak"
              "\tstrength_per_mille\telapsed_ms\tconfidence_total"
              "\tconfidence_samples\toverconfident_failures\tlast_attempt\n";
    for (const auto& [name, state] : skills_) {
        output << "skill\t" << projection_text(name) << '\t'
               << std::lround(state.overall_score() * full_strength) << '\t'
               << state.review.reviews << '\t' << state.review.interval_days
               << '\t' << state.review.last_review_unix << '\t'
               << state.review.due_unix << '\n';
        for (std::size_t index = 0; index < state.dimensions.size(); ++index) {
            const auto& dimension = state.dimensions[index];
            output << "evidence\t" << projection_text(name) << '\t'
                   << evidence_kind_name(evidence_at(index)) << '\t'
                   << dimension.attempts << '\t' << dimension.successes << '\t'
                   << dimension.hinted_successes << '\t' << dimension.streak
                   << '\t' << dimension.strength_per_mille << '\t'
                   << dimension.total_elapsed_milliseconds << '\t'
                   << dimension.confidence_total << '\t'
                   << dimension.confidence_samples << '\t'
                   << dimension.overconfident_failures << '\t'
                   << dimension.last_attempt_unix << '\n';
        }
    }
    output << "# bookmark\tname\tat\tkey=value...\n";
    for (const auto& [name, bookmark_value] : bookmarks_) {
        output << "bookmark\t" << projection_text(name) << '\t'
               << bookmark_value.at_unix;
        for (const auto& [key, value] : bookmark_value.values) {
            output << '\t' << projection_text(key) << '=' << projection_text(value);
        }
        output << '\n';
    }
    const int descriptor =
        ::open(events_path_.c_str(),
               O_RDONLY | O_CLOEXEC | open_flags_without_following());
    if (descriptor < 0) {
        if (errno == ENOENT) {
            atomic_write(projection_path_, output.str());
            return;
        }
        throw std::system_error(errno, std::generic_category(),
                                "open learner event log for projection");
    }
    try {
        if (::flock(descriptor, LOCK_SH) != 0) {
            throw std::system_error(errno, std::generic_category(),
                                    "lock learner event log for projection");
        }
        struct stat status {};
        if (::fstat(descriptor, &status) != 0) {
            throw std::system_error(errno, std::generic_category(),
                                    "inspect learner event log for projection");
        }
        validate_event_file_status(status);
        if (status.st_size < 0 ||
            static_cast<std::uintmax_t>(status.st_size) != event_bytes_) {
            static_cast<void>(::flock(descriptor, LOCK_UN));
            close_descriptor(descriptor);
            return;
        }
        atomic_write(projection_path_, output.str());
        static_cast<void>(::flock(descriptor, LOCK_UN));
        close_descriptor(descriptor);
    } catch (...) {
        static_cast<void>(::flock(descriptor, LOCK_UN));
        static_cast<void>(::close(descriptor));
        throw;
    }
}

}  // namespace rook
