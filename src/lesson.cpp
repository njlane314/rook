#include "rook/lesson.hpp"

#include "rook/game.hpp"
#include "rook/position.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>

namespace rook {

namespace {

constexpr std::uintmax_t maximum_lesson_size = 1024U * 1024U;
constexpr std::uintmax_t maximum_pgn_size = 8U * 1024U * 1024U;

bool has_control_byte(const std::string_view value) noexcept {
    return std::any_of(value.begin(), value.end(), [](const char ch) {
        const auto byte = static_cast<unsigned char>(ch);
        return byte < 0x20U || byte == 0x7fU;
    });
}

std::string trim(std::string value) {
    const auto first = std::find_if_not(
        value.begin(), value.end(), [](const char ch) {
            return std::isspace(static_cast<unsigned char>(ch)) != 0;
        });
    const auto last = std::find_if_not(
        value.rbegin(), value.rend(), [](const char ch) {
            return std::isspace(static_cast<unsigned char>(ch)) != 0;
        }).base();
    if (first >= last) {
        return {};
    }
    return {first, last};
}

std::string lower_case(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](const char ch) {
        return static_cast<char>(
            std::tolower(static_cast<unsigned char>(ch)));
    });
    return value;
}

std::vector<std::string> split_words(const std::string& value) {
    std::istringstream input(value);
    std::vector<std::string> words;
    for (std::string word; input >> word;) {
        words.push_back(std::move(word));
    }
    return words;
}

std::vector<std::string> split_pipe(const std::string& value) {
    std::vector<std::string> items;
    std::size_t start = 0;
    while (start <= value.size()) {
        const auto separator = value.find('|', start);
        const auto count = separator == std::string::npos
                               ? std::string::npos
                               : separator - start;
        auto item = trim(value.substr(start, count));
        if (!item.empty()) {
            items.push_back(std::move(item));
        }
        if (separator == std::string::npos) {
            break;
        }
        start = separator + 1;
    }
    return items;
}

unsigned parse_unsigned(const std::string_view text,
                        const std::filesystem::path& path,
                        const std::size_t line_number,
                        const std::string_view key) {
    unsigned value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size()) {
        throw std::runtime_error(path.string() + ":" +
                                 std::to_string(line_number) +
                                 ": invalid unsigned value for " +
                                 std::string(key));
    }
    return value;
}

bool valid_identifier(const std::string_view value, const bool allow_dot) {
    if (value.empty()) {
        return false;
    }
    for (const char ch : value) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
            ch == '-' || (allow_dot && ch == '.')) {
            continue;
        }
        return false;
    }
    return value.front() >= 'a' && value.front() <= 'z';
}

void reject_control_characters(const std::string_view line,
                               const std::filesystem::path& path,
                               const std::size_t line_number) {
    for (const char ch : line) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte < 0x20U || byte == 0x7fU) {
            throw std::runtime_error(path.string() + ":" +
                                     std::to_string(line_number) +
                                     ": control character in lesson text");
        }
    }
}

void insert_key(std::set<std::string>& keys,
                const std::string& key,
                const std::filesystem::path& path,
                const std::size_t line_number) {
    if (!keys.insert(key).second) {
        throw std::runtime_error(path.string() + ":" +
                                 std::to_string(line_number) +
                                 ": duplicate key " + key);
    }
}

std::filesystem::path checked_pgn_path(
    const std::filesystem::path& sidecar,
    const std::string_view name) {
    const std::filesystem::path relative{name};
    if (relative.empty() || relative.is_absolute() ||
        relative.extension() != ".pgn" ||
        relative.lexically_normal() != relative) {
        throw std::runtime_error(
            sidecar.string() + ": pgn must be a normal relative .pgn path");
    }

    auto candidate = sidecar.parent_path();
    for (auto component = relative.begin(); component != relative.end();
         ++component) {
        if (*component == "." || *component == ".." || component->empty()) {
            throw std::runtime_error(
                sidecar.string() + ": pgn path cannot leave the lesson directory");
        }
        candidate /= *component;
        std::error_code error;
        const auto status = std::filesystem::symlink_status(candidate, error);
        if (error) {
            throw std::runtime_error(sidecar.string() +
                                     ": cannot inspect pgn sidecar " +
                                     relative.generic_string());
        }
        if (std::filesystem::is_symlink(status)) {
            throw std::runtime_error(sidecar.string() +
                                     ": pgn sidecar cannot traverse a symlink: " +
                                     relative.generic_string());
        }
        const bool final = std::next(component) == relative.end();
        if ((!final && !std::filesystem::is_directory(status)) ||
            (final && !std::filesystem::is_regular_file(status))) {
            throw std::runtime_error(sidecar.string() +
                                     ": pgn sidecar is not a plain regular file: " +
                                     relative.generic_string());
        }
    }
    if (std::filesystem::file_size(candidate) > maximum_pgn_size) {
        throw std::runtime_error(sidecar.string() +
                                 ": pgn sidecar exceeds 8 MiB limit: " +
                                 relative.generic_string());
    }
    return candidate;
}

std::string read_pgn(const std::filesystem::path& sidecar,
                     const std::string_view name) {
    const auto path = checked_pgn_path(sidecar, name);
    const auto size = std::filesystem::file_size(path);
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error(sidecar.string() + ": cannot open pgn sidecar " +
                                 std::string(name));
    }
    std::string text(static_cast<std::size_t>(size), '\0');
    input.read(text.data(), static_cast<std::streamsize>(text.size()));
    if (input.gcount() != static_cast<std::streamsize>(text.size()) ||
        input.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error(sidecar.string() +
                                 ": pgn sidecar changed while it was read");
    }
    if (text.find('\0') != std::string::npos) {
        throw std::runtime_error(sidecar.string() +
                                 ": pgn sidecar contains a NUL byte");
    }
    return text;
}

Lesson parse_lesson(const std::filesystem::path& path) {
    const auto status = std::filesystem::symlink_status(path);
    if (std::filesystem::is_symlink(status) ||
        !std::filesystem::is_regular_file(status)) {
        throw std::runtime_error("lesson is not a plain regular file: " +
                                 path.string());
    }
    if (std::filesystem::file_size(path) > maximum_lesson_size) {
        throw std::runtime_error("lesson exceeds 1 MiB limit: " + path.string());
    }

    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("cannot open lesson: " + path.string());
    }

    Lesson lesson;
    std::optional<Checkpoint> current_checkpoint;
    std::string section;
    std::set<std::string> lesson_keys;
    std::set<std::string> checkpoint_keys;
    std::string line;
    std::size_t line_number = 0;
    bool saw_lesson_section = false;

    const auto finish_checkpoint = [&]() {
        if (current_checkpoint.has_value()) {
            lesson.checkpoints.push_back(std::move(*current_checkpoint));
            current_checkpoint.reset();
            checkpoint_keys.clear();
        }
    };

    while (std::getline(input, line)) {
        ++line_number;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        reject_control_characters(line, path, line_number);
        line = trim(std::move(line));
        if (line.empty() || line.front() == '#') {
            continue;
        }

        if (line.size() >= 2 && line.front() == '[' && line.back() == ']') {
            finish_checkpoint();
            section = trim(line.substr(1, line.size() - 2));
            if (section == "lesson") {
                if (saw_lesson_section || !lesson.checkpoints.empty()) {
                    throw std::runtime_error(path.string() + ":" +
                                             std::to_string(line_number) +
                                             ": duplicate or misplaced lesson section");
                }
                saw_lesson_section = true;
            } else if (section == "checkpoint") {
                if (!saw_lesson_section) {
                    throw std::runtime_error(path.string() + ":" +
                                             std::to_string(line_number) +
                                             ": checkpoint precedes lesson section");
                }
                current_checkpoint.emplace();
            } else {
                throw std::runtime_error(path.string() + ":" +
                                         std::to_string(line_number) +
                                         ": unknown section " + section);
            }
            continue;
        }

        const auto equals = line.find('=');
        if (equals == std::string::npos) {
            throw std::runtime_error(path.string() + ":" +
                                     std::to_string(line_number) +
                                     ": expected key=value");
        }
        const auto key = trim(line.substr(0, equals));
        const auto value = trim(line.substr(equals + 1));
        if (key.empty()) {
            throw std::runtime_error(path.string() + ":" +
                                     std::to_string(line_number) +
                                     ": empty key");
        }

        if (section == "lesson" && !current_checkpoint.has_value()) {
            insert_key(lesson_keys, key, path, line_number);
            if (key == "version") {
                lesson.version = parse_unsigned(value, path, line_number, key);
            } else if (key == "revision") {
                lesson.revision = value;
            } else if (key == "author") {
                lesson.author = value;
            } else if (key == "reviewer") {
                lesson.reviewer = value;
            } else if (key == "id") {
                lesson.id = value;
            } else if (key == "title") {
                lesson.title = value;
            } else if (key == "subtitle") {
                lesson.subtitle = value;
            } else if (key == "source") {
                lesson.source = value;
            } else if (key == "pgn") {
                lesson.pgn = value;
            } else if (key == "ability") {
                const auto parsed = parse_ability(value);
                if (!parsed.has_value()) {
                    throw std::runtime_error(path.string() + ":" +
                                             std::to_string(line_number) +
                                             ": unknown ability " + value);
                }
                lesson.ability = *parsed;
            } else if (key == "mode") {
                const auto parsed = parse_study_mode(value);
                if (!parsed.has_value()) {
                    throw std::runtime_error(path.string() + ":" +
                                             std::to_string(line_number) +
                                             ": unknown study mode " + value);
                }
                lesson.mode = *parsed;
            } else if (key == "topics") {
                lesson.topics = split_words(value);
            } else if (key == "fen") {
                lesson.fen = value;
            } else if (key == "moves") {
                lesson.moves = split_words(value);
            } else {
                throw std::runtime_error(path.string() + ":" +
                                         std::to_string(line_number) +
                                         ": unknown lesson key " + key);
            }
            continue;
        }

        if (section == "checkpoint" && current_checkpoint.has_value()) {
            auto& checkpoint = *current_checkpoint;
            insert_key(checkpoint_keys, key, path, line_number);
            if (key == "id") {
                checkpoint.id = value;
            } else if (key == "skill") {
                checkpoint.skill = value;
            } else if (key == "evidence") {
                const auto parsed = parse_evidence_kind(value);
                if (!parsed.has_value()) {
                    throw std::runtime_error(path.string() + ":" +
                                             std::to_string(line_number) +
                                             ": unknown evidence kind " + value);
                }
                checkpoint.evidence = *parsed;
            } else if (key == "transfer") {
                const auto parsed = parse_transfer_distance(value);
                if (!parsed.has_value()) {
                    throw std::runtime_error(path.string() + ":" +
                                             std::to_string(line_number) +
                                             ": unknown transfer distance " + value);
                }
                checkpoint.transfer = *parsed;
            } else if (key == "kind") {
                checkpoint.kind = value;
            } else if (key == "ply") {
                checkpoint.ply = parse_unsigned(value, path, line_number, key);
            } else if (key == "prompt") {
                checkpoint.prompt = value;
            } else if (key == "context") {
                checkpoint.context = value;
            } else if (key == "accepted") {
                checkpoint.accepted = value.find('|') == std::string::npos
                                          ? split_words(value)
                                          : split_pipe(value);
            } else if (key == "hints") {
                checkpoint.hints = split_pipe(value);
            } else if (key == "refutation") {
                checkpoint.refutation = value;
            } else if (key.starts_with("refutation.")) {
                auto response = lower_case(key.substr(std::string("refutation.").size()));
                if (response.empty()) {
                    throw std::runtime_error(path.string() + ":" +
                                             std::to_string(line_number) +
                                             ": response-specific refutation needs an answer");
                }
                checkpoint.response_refutations.emplace(std::move(response), value);
            } else if (key == "explanation") {
                checkpoint.explanation = value;
            } else if (key == "principle") {
                checkpoint.principle = value;
            } else if (key == "time_limit") {
                const auto seconds = parse_unsigned(value, path, line_number, key);
                if (seconds < 1U || seconds > 86'400U) {
                    throw std::runtime_error(path.string() + ":" +
                                             std::to_string(line_number) +
                                             ": time limit must be from 1 to 86400");
                }
                checkpoint.time_limit_seconds = seconds;
            } else if (key == "engine_depth") {
                const auto depth = parse_unsigned(value, path, line_number, key);
                if (depth < 1U || depth > 128U) {
                    throw std::runtime_error(path.string() + ":" +
                                             std::to_string(line_number) +
                                             ": engine depth must be from 1 to 128");
                }
                checkpoint.engine_depth = static_cast<int>(depth);
            } else {
                throw std::runtime_error(path.string() + ":" +
                                         std::to_string(line_number) +
                                         ": unknown checkpoint key " + key);
            }
            continue;
        }

        throw std::runtime_error(path.string() + ":" +
                                 std::to_string(line_number) +
                                 ": key outside a section");
    }
    finish_checkpoint();

    const std::vector<std::string> required_lesson_keys = {
        "version", "revision", "author", "reviewer", "id", "title",
        "source", "ability", "mode", "topics"};
    for (const auto& key : required_lesson_keys) {
        if (!lesson_keys.contains(key)) {
            throw std::runtime_error(path.string() +
                                     ": lesson is missing required key " + key);
        }
    }
    if (lesson.version != 1) {
        throw std::runtime_error(path.string() +
                                 ": unsupported lesson schema version " +
                                 std::to_string(lesson.version));
    }
    if (!valid_identifier(lesson.id, false)) {
        throw std::runtime_error(path.string() +
                                 ": lesson id must be lower-case and hyphenated");
    }
    if (!valid_identifier(lesson.revision, true)) {
        throw std::runtime_error(path.string() +
                                 ": revision must be a lower-case identifier");
    }
    if (lesson.author.empty() || lesson.reviewer.empty()) {
        throw std::runtime_error(path.string() +
                                 ": author and reviewer cannot be empty");
    }
    if (lesson.title.empty() || lesson.source.empty() || lesson.topics.empty()) {
        throw std::runtime_error(path.string() +
                                 ": title, source, and topics cannot be empty");
    }
    for (const auto& topic : lesson.topics) {
        if (!valid_identifier(topic, true)) {
            throw std::runtime_error(path.string() + ": invalid topic " + topic);
        }
    }
    if (lesson.checkpoints.empty()) {
        throw std::runtime_error(path.string() + ": lesson has no checkpoints");
    }

    const bool has_pgn = lesson_keys.contains("pgn");
    const bool has_fen = lesson_keys.contains("fen");
    const bool has_moves = lesson_keys.contains("moves");
    if (has_pgn == has_fen || (has_pgn && has_moves)) {
        throw std::runtime_error(
            path.string() +
            ": lesson must contain exactly one source form: pgn or fen[/moves]");
    }
    if (has_pgn) {
        try {
            const Game game = Game::from_pgn(read_pgn(path, lesson.pgn));
            lesson.fen = game.starting_position().fen();
            lesson.moves.clear();
            lesson.moves.reserve(game.main_line().plies().size());
            for (const auto& ply : game.main_line().plies()) {
                lesson.moves.push_back(ply.move.uci());
            }
        } catch (const PgnError& error) {
            throw std::runtime_error(path.string() + ": invalid pgn sidecar " +
                                     lesson.pgn + ": " + error.what());
        }
    }

    std::set<std::string> checkpoint_ids;
    std::size_t previous_ply = 0;
    for (const auto& checkpoint : lesson.checkpoints) {
        if (!valid_identifier(checkpoint.id, false) ||
            !valid_identifier(checkpoint.skill, true) ||
            checkpoint.kind.empty() || checkpoint.prompt.empty()) {
            throw std::runtime_error(path.string() +
                                     ": checkpoint has invalid required fields");
        }
        if (checkpoint.ply > lesson.moves.size()) {
            throw std::runtime_error(path.string() +
                                     ": checkpoint ply exceeds authored line");
        }
        if (checkpoint.ply < previous_ply) {
            throw std::runtime_error(path.string() +
                                     ": checkpoint plies must be non-decreasing");
        }
        previous_ply = checkpoint.ply;
        if (checkpoint.kind != "move" && checkpoint.kind != "plan") {
            throw std::runtime_error(path.string() +
                                     ": checkpoint kind must be move or plan");
        }
        if (checkpoint.accepted.empty() || checkpoint.explanation.empty() ||
            checkpoint.principle.empty() || checkpoint.refutation.empty()) {
            throw std::runtime_error(path.string() +
                                     ": checkpoint rubric is incomplete");
        }
        if (!checkpoint_ids.insert(checkpoint.id).second) {
            throw std::runtime_error(path.string() +
                                     ": duplicate checkpoint id " + checkpoint.id);
        }
    }

    auto position = Position::from_fen(lesson.fen);
    std::vector<Position> positions;
    positions.reserve(lesson.moves.size() + 1);
    positions.push_back(position);
    for (const auto& move : lesson.moves) {
        try {
            position = position.play_uci(move);
        } catch (const std::exception& error) {
            throw std::runtime_error(path.string() + ": illegal authored move " +
                                     move + ": " + error.what());
        }
        positions.push_back(position);
    }
    for (const auto& checkpoint : lesson.checkpoints) {
        if (checkpoint.kind != "move") {
            continue;
        }
        const auto& checkpoint_position = positions.at(checkpoint.ply);
        for (const auto& accepted : checkpoint.accepted) {
            try {
                static_cast<void>(checkpoint_position.parse_uci(accepted));
            } catch (const std::exception& error) {
                throw std::runtime_error(path.string() + ": checkpoint " +
                                         checkpoint.id +
                                         " accepts illegal move " + accepted +
                                         ": " + error.what());
            }
        }
    }

    return lesson;
}

}  // namespace

std::string Checkpoint::refutation_for(const std::string_view response) const {
    const auto found = response_refutations.find(lower_case(std::string(response)));
    return found == response_refutations.end() ? refutation : found->second;
}

void LessonStore::load_directory(const std::filesystem::path& directory) {
    lessons_.clear();
    if (has_control_byte(directory.string())) {
        throw std::runtime_error("lesson directory path contains a control byte");
    }
    const auto status = std::filesystem::symlink_status(directory);
    if (!std::filesystem::exists(status) ||
        !std::filesystem::is_directory(status) ||
        std::filesystem::is_symlink(status)) {
        throw std::runtime_error("lesson directory is not a plain directory: " +
                                 directory.string());
    }

    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        if (entry.path().extension() == ".rook" &&
            has_control_byte(entry.path().filename().string())) {
            throw std::runtime_error(
                "lesson directory contains a filename with a control byte");
        }
        const auto entry_status = entry.symlink_status();
        if (std::filesystem::is_symlink(entry_status)) {
            if (entry.path().extension() == ".rook") {
                throw std::runtime_error("lesson symlinks are not accepted: " +
                                         entry.path().string());
            }
            continue;
        }
        if (std::filesystem::is_regular_file(entry_status) &&
            entry.path().extension() == ".rook") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());

    for (const auto& file : files) {
        lessons_.push_back(parse_lesson(file));
    }
    if (lessons_.empty()) {
        throw std::runtime_error("no .rook lessons found in " + directory.string());
    }
    std::set<std::string> lesson_ids;
    for (const auto& lesson : lessons_) {
        if (!lesson_ids.insert(lesson.id).second) {
            throw std::runtime_error("duplicate lesson id: " + lesson.id);
        }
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
