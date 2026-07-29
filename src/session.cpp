#include "rook/session.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace rook {

namespace {

constexpr std::array<EvidenceKind, evidence_dimension_count> evidence_kinds = {
    EvidenceKind::recognition,
    EvidenceKind::explanation,
    EvidenceKind::calculation,
    EvidenceKind::execution,
    EvidenceKind::transfer,
    EvidenceKind::retention,
};

std::string lower_case(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](const char ch) {
        return static_cast<char>(
            std::tolower(static_cast<unsigned char>(ch)));
    });
    return value;
}

std::string join(const std::vector<std::string>& values,
                 const std::string_view separator = " ") {
    std::ostringstream output;
    for (std::size_t index = 0; index < values.size(); ++index) {
        if (index != 0) {
            output << separator;
        }
        output << values[index];
    }
    return output.str();
}

std::string percentage(const double value) {
    return std::to_string(static_cast<int>(std::round(value * 100.0))) + '%';
}

std::string evidence_bar(const double value) {
    constexpr int width = 10;
    const int filled = std::clamp(
        static_cast<int>(std::round(value * static_cast<double>(width))), 0,
        width);
    std::string result = "[";
    result.append(static_cast<std::size_t>(filled), '#');
    result.append(static_cast<std::size_t>(width - filled), '.');
    result.push_back(']');
    return result;
}

std::int64_t unix_time() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::optional<std::size_t> parse_size(const std::string_view text) {
    std::size_t value = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

bool stored_true(const std::map<std::string, std::string>& values,
                 const std::string_view key) {
    const auto found = values.find(std::string(key));
    return found != values.end() && found->second == "1";
}

bool valid_object_id(const std::string_view value) noexcept {
    if (value.empty() || value.front() < 'a' || value.front() > 'z') {
        return false;
    }
    return std::all_of(value.begin(), value.end(), [](const char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
               ch == '-' || ch == '_' || ch == '.';
    });
}

std::string normalise_response(std::string response) {
    response = lower_case(std::move(response));
    std::string result;
    bool pending_space = false;
    for (const char ch : response) {
        if (std::isspace(static_cast<unsigned char>(ch)) != 0) {
            pending_space = !result.empty();
            continue;
        }
        if (pending_space) {
            result.push_back(' ');
            pending_space = false;
        }
        result.push_back(ch);
    }
    return result;
}

bool accepted_response(const Checkpoint& checkpoint,
                       const std::string_view response) {
    return std::any_of(
        checkpoint.accepted.begin(), checkpoint.accepted.end(),
        [response](const std::string& accepted) {
            return normalise_response(accepted) == response;
        });
}

std::string assessment_line(const std::string_view heading,
                            const std::string_view result) {
    std::ostringstream output;
    output << std::left << std::setw(12) << heading << result;
    return output.str();
}

}  // namespace

TutorSession::TutorSession(const LessonStore& lessons,
                           LearnerModel& learner,
                           AnalysisWorker& analysis)
    : lessons_(lessons),
      learner_(learner),
      analysis_(analysis),
      policy_(TeachingPolicy::for_ability(
          learner.ability_profile().ability)),
      checkpoint_started_(std::chrono::steady_clock::now()) {
    restore_bookmark();
}

const Checkpoint* TutorSession::checkpoint() const {
    if (lesson_ == nullptr || checkpoint_index_ >= lesson_->checkpoints.size()) {
        return nullptr;
    }
    return &lesson_->checkpoints[checkpoint_index_];
}

Position TutorSession::checkpoint_position() const {
    if (lesson_ == nullptr || checkpoint() == nullptr) {
        return Position::initial();
    }
    auto position = Position::from_fen(lesson_->fen);
    for (std::size_t index = 0; index < checkpoint()->ply; ++index) {
        position = position.play_uci(lesson_->moves.at(index));
    }
    return position;
}

void TutorSession::reset_checkpoint() {
    analysis_.cancel();
    hint_level_ = 0;
    attempted_ = false;
    correct_ = false;
    explained_ = false;
    failed_before_success_ = false;
    revealed_ = false;
    review_session_ = false;
    review_due_ = false;
    confidence_.reset();
    committed_move_.reset();
    displayed_move_.reset();
    candidate_move_.reset();
    analysis_search_moves_.clear();
    analysis_id_.reset();
    preserved_analysis_request_id_.reset();
    preserved_analysis_.reset();
    checkpoint_started_ = std::chrono::steady_clock::now();
}

bool TutorSession::advance() {
    if (lesson_ == nullptr ||
        checkpoint_index_ + 1 >= lesson_->checkpoints.size()) {
        return false;
    }
    ++checkpoint_index_;
    reset_checkpoint();
    save_bookmark();
    return true;
}

Reply TutorSession::open_lesson(const Lesson& lesson,
                                const std::size_t checkpoint_index,
                                const std::string_view heading) {
    if (checkpoint_index >= lesson.checkpoints.size()) {
        throw std::out_of_range("checkpoint index outside lesson");
    }
    lesson_ = &lesson;
    checkpoint_index_ = checkpoint_index;
    reset_checkpoint();
    save_bookmark();

    Reply reply;
    reply.lines.emplace_back(std::string(heading) + "  " + lesson.title);
    if (!lesson.subtitle.empty()) {
        reply.lines.push_back(lesson.subtitle);
    }
    reply.lines.emplace_back("TRACK   " + std::string(ability_name(lesson.ability)) +
                             " / " + std::string(study_mode_name(lesson.mode)));
    reply.redraw = true;
    return reply;
}

const Lesson* TutorSession::lesson_for_skill(
    const std::string_view skill,
    std::size_t* const checkpoint_index,
    const bool limit_to_ability) const {
    struct Candidate {
        const Lesson* lesson = nullptr;
        std::size_t checkpoint = 0;
        int distance = 0;
    };
    const auto distance_rank = [](const TransferDistance distance) {
        switch (distance) {
            case TransferDistance::source:
                return 0;
            case TransferDistance::near:
                return 1;
            case TransferDistance::far:
                return 2;
        }
        return 0;
    };

    std::array<bool, 3> successful{};
    for (const auto& attempt : learner_.attempts()) {
        const bool explained = std::any_of(
            learner_.decision_traces().begin(),
            learner_.decision_traces().end(),
            [&attempt](const DecisionTrace& trace) {
                return trace.kind == "explanation" &&
                       trace.lesson == attempt.lesson &&
                       trace.checkpoint == attempt.checkpoint &&
                       trace.content_revision == attempt.content_revision;
            });
        if (attempt.skill == skill && attempt.success && explained) {
            successful[static_cast<std::size_t>(
                distance_rank(attempt.transfer))] = true;
        }
    }

    std::vector<Candidate> candidates;
    for (const auto& lesson : lessons_.all()) {
        if (limit_to_ability &&
            ability_rank(lesson.ability) >
                ability_rank(learner_.ability_profile().ability)) {
            continue;
        }
        for (std::size_t index = 0; index < lesson.checkpoints.size(); ++index) {
            if (lesson.checkpoints[index].skill == skill) {
                candidates.push_back(Candidate{
                    &lesson, index,
                    distance_rank(lesson.checkpoints[index].transfer)});
            }
        }
    }
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const Candidate& left, const Candidate& right) {
                         return left.distance < right.distance;
                     });
    if (candidates.empty()) {
        return nullptr;
    }
    const auto selected = std::find_if(
        candidates.begin(), candidates.end(), [&successful](const Candidate& item) {
            return !successful[static_cast<std::size_t>(item.distance)];
        });
    const auto& result = selected == candidates.end() ? candidates.back() : *selected;
    if (checkpoint_index != nullptr) {
        *checkpoint_index = result.checkpoint;
    }
    return result.lesson;
}

std::optional<AnalysisResult> TutorSession::current_analysis() const {
    if (!analysis_id_.has_value()) {
        return std::nullopt;
    }
    return analysis_.poll(*analysis_id_);
}

void TutorSession::append_analysis(Reply& reply) {
    if (!analysis_id_.has_value()) {
        if (preserved_analysis_.has_value()) {
            reply.lines.emplace_back("PRESERVED  " + *preserved_analysis_);
        } else {
            reply.lines.emplace_back(
                "No post-commit analysis has been requested.");
        }
        return;
    }
    if (analysis_.busy(*analysis_id_)) {
        reply.lines.emplace_back(
            "ANALYSIS  pending; the command line remains available");
        return;
    }
    const auto result = current_analysis();
    if (!result.has_value()) {
        reply.lines.emplace_back("ANALYSIS  no current result");
        return;
    }
    if (result->cancelled) {
        reply.lines.emplace_back("ANALYSIS  cancelled");
        return;
    }
    if (result->error.has_value()) {
        reply.diagnostics.emplace_back("rook: analysis failed: " +
                                       *result->error);
        reply.exit_code = 1;
        return;
    }
    reply.lines.emplace_back(
        "ANALYSIS  " + result->engine + " / depth " +
        std::to_string(result->request.depth) + " / multipv " +
        std::to_string(result->request.multi_pv) + " / request " +
        std::to_string(result->request.id) +
        (!result->request.search_moves.empty()
             ? " / roots " + join(result->request.search_moves, ",")
             : std::string{}));
    for (const auto& variation : result->lines) {
        reply.lines.emplace_back("  " + std::to_string(variation.rank) +
                                 "  " + variation.score.text() + "  " +
                                 join(variation.moves));
    }
    if (!result->best_move.empty()) {
        reply.lines.emplace_back(
            (result->request.search_moves.size() == 1 ? "SEARCHED  "
                                                      : "BEST      ") +
            result->best_move);
    }
    if (preserved_analysis_request_id_ != result->request.id) {
        std::string summary = result->engine + " / hash " +
                              std::to_string(result->request.position_hash) +
                              " / depth " +
                              std::to_string(result->request.depth) +
                              " / multipv " +
                              std::to_string(result->request.multi_pv) +
                              (!result->request.search_moves.empty()
                                   ? " / roots " +
                                         join(result->request.search_moves, ",")
                                   : std::string{}) +
                              " / best " + result->best_move;
        for (const auto& variation : result->lines) {
            summary += " / pv" + std::to_string(variation.rank) + " " +
                       variation.score.text() + " " + join(variation.moves);
        }
        record_trace("analysis", summary);
        preserved_analysis_request_id_ = result->request.id;
        preserved_analysis_ = std::move(summary);
        save_bookmark();
    }
}

void TutorSession::start_analysis() {
    analysis_.cancel();
    analysis_id_.reset();
    if (!attempted_ || !analysis_.available() || checkpoint() == nullptr ||
        checkpoint()->kind != "move" || !committed_move_.has_value()) {
        return;
    }
    const int depth = checkpoint()->engine_depth > 0
                          ? checkpoint()->engine_depth
                          : policy_.default_engine_depth;
    analysis_search_moves_ = {*committed_move_};
    analysis_id_ = analysis_.submit(checkpoint_position().fen(), depth, 1,
                                    analysis_search_moves_);
}

std::uint64_t TutorSession::elapsed_milliseconds() const {
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - checkpoint_started_);
    if (elapsed.count() <= 0) {
        return 0;
    }
    return static_cast<std::uint64_t>(elapsed.count());
}

void TutorSession::record_trace(std::string kind, std::string response) {
    if (lesson_ == nullptr || checkpoint() == nullptr) {
        return;
    }
    DecisionTrace trace;
    trace.at_unix = unix_time();
    trace.kind = std::move(kind);
    trace.lesson = lesson_->id;
    trace.checkpoint = checkpoint()->id;
    trace.content_revision = lesson_->revision;
    trace.skill = checkpoint()->skill;
    trace.evidence = checkpoint()->evidence;
    trace.transfer = checkpoint()->transfer;
    trace.response = std::move(response);
    trace.hints = hint_level_;
    trace.elapsed_milliseconds = elapsed_milliseconds();
    trace.confidence = confidence_;
    learner_.record_trace(std::move(trace));
}

Reply TutorSession::submit(const std::string_view kind, std::string response) {
    Reply reply;
    const auto* current = checkpoint();
    if (lesson_ == nullptr || current == nullptr) {
        reply.diagnostics.emplace_back(
            "rook: no lesson is active; use 'lessons', then 'study <id>'");
        reply.exit_code = 64;
        return reply;
    }
    if (current->kind != kind) {
        reply.diagnostics.emplace_back("rook: this checkpoint expects '" +
                                       current->kind + " <answer>'");
        reply.exit_code = 64;
        return reply;
    }
    if (response.empty()) {
        reply.diagnostics.emplace_back("rook: a committed response cannot be empty");
        reply.exit_code = 64;
        return reply;
    }
    if (revealed_) {
        reply.lines.emplace_back(
            "The answer was revealed; this checkpoint cannot award evidence. Use 'next'.");
        return reply;
    }
    if (correct_) {
        reply.lines.emplace_back(
            "Checkpoint already accepted. Use 'why', 'remember', or 'next'.");
        return reply;
    }

    response = normalise_response(std::move(response));
    const auto stated_confidence = confidence_;
    bool legal = true;
    if (kind == "move") {
        analysis_.cancel();
        analysis_id_.reset();
        analysis_search_moves_.clear();
        preserved_analysis_request_id_.reset();
        preserved_analysis_.reset();
        committed_move_.reset();
        try {
            static_cast<void>(checkpoint_position().parse_uci(response));
            committed_move_ = response;
        } catch (const std::exception& error) {
            legal = false;
            const bool assisted_by_retry = failed_before_success_;
            const auto elapsed = elapsed_milliseconds();
            const auto limit_milliseconds =
                static_cast<std::uint64_t>(current->time_limit_seconds) *
                1'000ULL;
            attempted_ = true;
            failed_before_success_ = true;
            candidate_move_.reset();

            Attempt attempt;
            attempt.at_unix = unix_time();
            attempt.lesson = lesson_->id;
            attempt.checkpoint = current->id;
            attempt.content_revision = lesson_->revision;
            attempt.skill = current->skill;
            attempt.evidence = review_session_ && review_due_
                                   ? EvidenceKind::retention
                                   : current->evidence;
            attempt.transfer = current->transfer;
            attempt.response = response;
            attempt.success = false;
            attempt.hints = hint_level_;
            attempt.retry_assisted = assisted_by_retry;
            attempt.timed_out = limit_milliseconds != 0 &&
                                elapsed > limit_milliseconds;
            attempt.elapsed_milliseconds = elapsed;
            attempt.confidence = stated_confidence;
            learner_.record_attempt(std::move(attempt));
            confidence_.reset();

            reply.lines.emplace_back(assessment_line("LEGALITY", "illegal"));
            reply.lines.emplace_back(assessment_line("OBJECTIVE", "not assessed"));
            reply.lines.emplace_back(assessment_line("CONCEPT", "not assessed"));
            reply.lines.emplace_back(std::string("CAUSE       ") + error.what());
            reply.lines.emplace_back(
                "The response is retained as evidence; retry from the lesson position.");
            reply.exit_code = 65;
            save_bookmark();
            return reply;
        }
    }

    const bool success = accepted_response(*current, response);
    const bool assisted_by_retry = failed_before_success_;
    const auto elapsed = elapsed_milliseconds();
    const auto limit_milliseconds =
        static_cast<std::uint64_t>(current->time_limit_seconds) * 1'000ULL;
    const bool over_time = limit_milliseconds != 0 && elapsed > limit_milliseconds;
    const auto evidence_hints = hint_level_;
    attempted_ = true;
    candidate_move_.reset();
    correct_ = success;
    explained_ = false;
    if (!success) {
        failed_before_success_ = true;
    } else if (kind == "move") {
        displayed_move_ = response;
    }

    Attempt attempt;
    attempt.at_unix = unix_time();
    attempt.lesson = lesson_->id;
    attempt.checkpoint = current->id;
    attempt.content_revision = lesson_->revision;
    attempt.skill = current->skill;
    attempt.evidence = review_session_ && review_due_
                           ? EvidenceKind::retention
                           : current->evidence;
    attempt.transfer = current->transfer;
    attempt.response = response;
    attempt.success = success;
    attempt.hints = evidence_hints;
    attempt.retry_assisted = assisted_by_retry;
    attempt.timed_out = over_time;
    attempt.elapsed_milliseconds = elapsed;
    attempt.confidence = stated_confidence;
    learner_.record_attempt(std::move(attempt));
    confidence_.reset();

    start_analysis();
    if (kind == "move") {
        reply.lines.emplace_back(assessment_line("LEGALITY", legal ? "legal" : "illegal"));
        reply.lines.emplace_back(assessment_line(
            "OBJECTIVE", analysis_.available() ? "analysis pending" : "not measured"));
    } else {
        reply.lines.emplace_back(assessment_line("LEGALITY", "not applicable to a plan"));
        reply.lines.emplace_back(assessment_line("OBJECTIVE", "not measured"));
    }
    reply.lines.emplace_back(assessment_line(
        "CONCEPT", success ? "demonstrated" : "not yet demonstrated"));
    if (current->time_limit_seconds != 0) {
        reply.lines.emplace_back(
            "TIME        " + std::to_string(elapsed) + "ms / " +
            std::to_string(current->time_limit_seconds) + "s target" +
            (over_time ? "; outside target, so timing counts as assistance"
                       : "; within target"));
    }

    if (success) {
        reply.lines.emplace_back("COMMITTED   " + response);
        if (assisted_by_retry) {
            reply.lines.emplace_back(
                "Accepted after a retry; the refutation counts as assistance.");
        } else if (hint_level_ == 0) {
            reply.lines.emplace_back("Accepted without a hint.");
        } else {
            reply.lines.emplace_back("Accepted with " +
                                     std::to_string(hint_level_) + " hint(s).");
        }
        reply.lines.emplace_back("Use 'why' for the causal explanation.");
    } else {
        reply.lines.emplace_back("NOT YET     " + response);
        reply.lines.emplace_back("CAUSE       " + current->refutation_for(response));
        reply.lines.emplace_back("Retry, inspect the position, or ask for 'hint'.");
    }
    reply.redraw = kind == "move";
    save_bookmark();
    return reply;
}

Reply TutorSession::dispatch(const std::string_view input) {
    if (std::all_of(input.begin(), input.end(), [](const char ch) {
            return std::isspace(static_cast<unsigned char>(ch)) != 0;
        })) {
        return {};
    }
    try {
        return handle(parse_command(input));
    } catch (const CommandError& error) {
        Reply reply;
        reply.diagnostics.emplace_back("rook: " + std::string(error.what()));
        reply.exit_code = 64;
        return reply;
    }
}

Reply TutorSession::handle(const Command& command) {
    return std::visit([this](const auto& value) { return on(value); }, command);
}

Reply TutorSession::on(const HelpCommand&) {
    Reply reply;
    reply.lines = {
        "STUDY",
        "  lessons                         list the curriculum",
        "  levels | level <name>           inspect or set disclosure level",
        "  learn [topic]                   open level-appropriate guided work",
        "  study <lesson>                  open a named lesson",
        "  practise [skill]                train the weakest evidence",
        "  review [due|next|skill|game:last] retrieve blind material",
        "  rehearse repertoire:<side>      rehearse opening decisions",
        "  prepare opponent:<id>           open blind preparation work",
        "  research position:current       run unrestricted post-commit work",
        "",
        "DECIDE",
        "  show | inspect                  draw or observe the position",
        "  confidence <0..100>             calibrate the next attempt",
        "  candidate <move> [\"reason\"]   record without grading",
        "  line <move>...                  record a legal variation",
        "  compare <move> <move>...        search named committed roots",
        "  move <uci> | plan <answer>      commit a response",
        "  hint | why | reveal | source   disclose in causal order",
        "  remember | next | prev | skip  retain or navigate",
        "",
        "INSTRUMENT",
        "  status | engine | clear | quit",
        "",
        "Commands retain the same meaning at every level. Quoted prose is",
        "accepted only for plan answers and candidate reasons."};
    return reply;
}

Reply TutorSession::on(const QuitCommand&) {
    save_bookmark();
    Reply reply;
    reply.lines.emplace_back("Session preserved. Goodbye.");
    reply.quit = true;
    return reply;
}

Reply TutorSession::on(const ClearCommand&) {
    Reply reply;
    reply.clear = true;
    reply.redraw = lesson_ != nullptr;
    return reply;
}

Reply TutorSession::on(const LessonsCommand&) {
    Reply reply;
    reply.lines.emplace_back("LESSONS");
    for (const auto& lesson : lessons_.all()) {
        std::ostringstream line;
        line << "  " << std::left << std::setw(12)
             << ability_name(lesson.ability) << std::setw(11)
             << study_mode_name(lesson.mode) << std::setw(22) << lesson.id
             << lesson.title;
        reply.lines.push_back(line.str());
    }
    return reply;
}

Reply TutorSession::on(const LevelsCommand&) {
    Reply reply;
    reply.lines.emplace_back("LEVELS");
    for (const auto ability : {Ability::beginner, Ability::developing,
                               Ability::strong, Ability::grandmaster}) {
        const bool current = ability == learner_.ability_profile().ability;
        reply.lines.emplace_back(std::string(current ? "* " : "  ") +
                                 std::string(ability_name(ability)) + "  --  " +
                                 std::string(ability_description(ability)));
    }
    reply.lines.emplace_back(
        "Levels change material, disclosure, and research depth, never command meaning.");
    return reply;
}

Reply TutorSession::on(const LevelCommand& command) {
    const auto ability = parse_ability(command.level);
    if (!ability.has_value()) {
        Reply reply;
        reply.diagnostics.emplace_back(
            "rook: unknown level '" + command.level +
            "'; use beginner, developing, strong, or grandmaster");
        reply.exit_code = 64;
        return reply;
    }
    learner_.set_ability(*ability);
    policy_ = TeachingPolicy::for_ability(*ability);
    save_bookmark();
    Reply reply;
    reply.lines.emplace_back("LEVEL  " + std::string(ability_name(*ability)));
    reply.lines.emplace_back(std::string(ability_description(*ability)) + '.');
    return reply;
}

Reply TutorSession::on(const LearnCommand& command) {
    const auto ability = learner_.ability_profile().ability;
    const Lesson* lesson = nullptr;
    if (command.topic.has_value()) {
        lesson = lessons_.best_matching(ability, std::nullopt, *command.topic);
    } else {
        lesson = lessons_.best_matching(ability, default_study_mode(ability));
        if (lesson == nullptr) {
            lesson = lessons_.best_matching(ability, std::nullopt);
        }
    }
    if (lesson == nullptr) {
        Reply reply;
        reply.diagnostics.emplace_back(
            command.topic.has_value()
                ? "rook: no guided material matches topic '" + *command.topic + "'"
                : "rook: no guided material is available at this level");
        reply.exit_code = 66;
        return reply;
    }
    return open_lesson(*lesson, 0, "LEARN");
}

Reply TutorSession::on(const StudyCommand& command) {
    const auto* lesson = lessons_.find(command.lesson);
    if (lesson == nullptr) {
        Reply reply;
        reply.diagnostics.emplace_back("rook: unknown lesson '" + command.lesson +
                                       "'; use 'lessons'");
        reply.exit_code = 66;
        return reply;
    }
    return open_lesson(*lesson, 0, "STUDY");
}

Reply TutorSession::on(const ReviewCommand& command) {
    std::string skill;
    bool due = false;
    const Lesson* lesson = nullptr;
    std::size_t index = 0;
    if (command.selector.has_value() && *command.selector == "game:last") {
        lesson = lessons_.last_imported_game();
        if (lesson == nullptr) {
            Reply reply;
            reply.diagnostics.emplace_back(
                "rook: no imported game checkpoint is available");
            reply.exit_code = 66;
            return reply;
        }
        skill = lesson->checkpoints.front().skill;
    } else if (command.selector.has_value() && *command.selector != "due" &&
        *command.selector != "next") {
        skill = *command.selector;
        if (skill.starts_with("skill:")) {
            skill.erase(0, std::string("skill:").size());
        }
    } else {
        auto queue = learner_.due_reviews();
        if (queue.empty() && command.selector.has_value() &&
            *command.selector == "next") {
            queue = learner_.review_queue();
        }
        if (queue.empty()) {
            Reply reply;
            reply.lines.emplace_back("No retained concept is due for review.");
            return reply;
        }
        skill = queue.front().skill;
        due = queue.front().due;
    }

    if (!due) {
        const auto queue = learner_.review_queue();
        const auto item = std::find_if(
            queue.begin(), queue.end(), [&skill](const ReviewItem& candidate) {
                return candidate.skill == skill;
            });
        due = item != queue.end() && item->due;
    }

    if (lesson == nullptr) {
        lesson = lesson_for_skill(skill, &index);
        if (lesson == nullptr) {
            lesson = lesson_for_skill(skill, &index, false);
        }
    }
    if (lesson == nullptr) {
        Reply reply;
        reply.diagnostics.emplace_back("rook: no review checkpoint teaches '" +
                                       skill + "'");
        reply.exit_code = 66;
        return reply;
    }
    auto reply = open_lesson(*lesson, index, "REVIEW");
    review_session_ = true;
    review_due_ = due;
    save_bookmark();
    reply.lines.clear();
    reply.lines.emplace_back(due ? "REVIEW  blind delayed retrieval"
                                 : "REVIEW  early blind rehearsal");
    reply.lines.emplace_back(
        "Theme labels are hidden; answer from the position before asking for hints.");
    return reply;
}

Reply TutorSession::on(const PractiseCommand& command) {
    std::string skill;
    if (command.skill.has_value()) {
        skill = *command.skill;
    } else {
        const auto weak = learner_.weak_skills();
        if (!weak.empty()) {
            skill = weak.front().skill;
        }
    }

    std::size_t index = 0;
    const Lesson* lesson = nullptr;
    if (!skill.empty()) {
        lesson = lesson_for_skill(skill, &index);
    } else {
        const auto ability = learner_.ability_profile().ability;
        lesson = lessons_.best_matching(ability, StudyMode::train);
        if (lesson == nullptr) {
            lesson = lessons_.best_matching(ability, std::nullopt);
        }
    }
    if (lesson == nullptr) {
        Reply reply;
        reply.diagnostics.emplace_back(
            skill.empty() ? "rook: no practice material is available"
                          : "rook: no practice checkpoint teaches '" + skill + "'");
        reply.exit_code = 66;
        return reply;
    }
    return open_lesson(*lesson, index, "PRACTICE");
}

Reply TutorSession::on(const CompareCommand& command) {
    Reply reply;
    if (checkpoint() == nullptr) {
        reply.diagnostics.emplace_back(
            "rook: no lesson is active; comparison needs a position");
        reply.exit_code = 64;
        return reply;
    }
    if (checkpoint()->kind != "move") {
        reply.diagnostics.emplace_back(
            "rook: move comparison is unavailable at a plan checkpoint");
        reply.exit_code = 64;
        return reply;
    }

    std::vector<std::string> root_moves;
    if (committed_move_.has_value()) {
        root_moves.push_back(*committed_move_);
    }
    for (const auto& text : command.moves) {
        const auto move = lower_case(text);
        try {
            const auto canonical = checkpoint_position().parse_uci(move).uci();
            if (std::find(root_moves.begin(), root_moves.end(), canonical) ==
                root_moves.end()) {
                root_moves.push_back(canonical);
            }
        } catch (const std::exception&) {
        }
    }
    if (committed_move_.has_value() && analysis_.available() &&
        root_moves != analysis_search_moves_) {
        analysis_.cancel();
        analysis_id_.reset();
        preserved_analysis_request_id_.reset();
        preserved_analysis_.reset();
        analysis_search_moves_ = root_moves;
        const int depth = checkpoint()->engine_depth > 0
                              ? checkpoint()->engine_depth
                              : policy_.default_engine_depth;
        analysis_id_ = analysis_.submit(
            checkpoint_position().fen(), depth,
            static_cast<int>(analysis_search_moves_.size()),
            analysis_search_moves_);
        save_bookmark();
    }

    record_trace("compare", join(command.moves));
    const auto analysis = current_analysis();
    const bool analysis_failed =
        analysis.has_value() && analysis->error.has_value();
    if (analysis_failed) {
        reply.diagnostics.emplace_back("rook: analysis failed: " +
                                       *analysis->error);
        reply.exit_code = 1;
    }
    reply.lines.emplace_back("COMPARISON");
    for (const auto& text : command.moves) {
        const auto move = lower_case(text);
        std::ostringstream line;
        line << "  " << std::left << std::setw(7) << move;
        try {
            static_cast<void>(checkpoint_position().parse_uci(move));
            line << "legal";
        } catch (const std::exception&) {
            line << "illegal";
            reply.lines.push_back(line.str());
            continue;
        }
        if (!committed_move_.has_value()) {
            line << "  evaluation withheld";
        } else {
            line << (accepted_response(*checkpoint(), move)
                         ? "  concept:yes"
                         : "  concept:no");
            if (analysis.has_value() && !analysis->error.has_value() &&
                !analysis->cancelled) {
                const auto found = std::find_if(
                    analysis->lines.begin(), analysis->lines.end(),
                    [&move](const AnalysisLine& variation) {
                        return !variation.moves.empty() &&
                               variation.moves.front() == move;
                    });
                if (found != analysis->lines.end()) {
                    line << "  engine:" << found->score.text();
                } else {
                    line << "  engine:no-score";
                }
            } else if (analysis_failed) {
                line << "  engine:failed";
            } else if (analysis.has_value() && analysis->cancelled) {
                line << "  engine:cancelled";
            } else if (analysis_id_.has_value() &&
                       analysis_.busy(*analysis_id_)) {
                line << "  engine:pending";
            } else if (analysis_.available()) {
                line << "  engine:no-result";
            } else {
                line << "  engine:unavailable";
            }
        }
        reply.lines.push_back(line.str());
    }
    if (!committed_move_.has_value()) {
        reply.lines.emplace_back(
            "Commit first; ROOK will not turn candidate generation into answer browsing.");
    }
    save_bookmark();
    return reply;
}

Reply TutorSession::on(const RehearseCommand& command) {
    constexpr std::string_view prefix = "repertoire:";
    if (!command.object.starts_with(prefix)) {
        Reply reply;
        reply.diagnostics.emplace_back(
            "rook: rehearse expects repertoire:white or repertoire:black");
        reply.exit_code = 64;
        return reply;
    }
    const auto side = command.object.substr(prefix.size());
    if (side != "white" && side != "black") {
        Reply reply;
        reply.diagnostics.emplace_back(
            "rook: repertoire side must be white or black");
        reply.exit_code = 64;
        return reply;
    }
    const auto topic = "repertoire-" + side;
    const auto* lesson = lessons_.best_matching(
        learner_.ability_profile().ability, std::nullopt, topic);
    if (lesson == nullptr) {
        Reply reply;
        reply.diagnostics.emplace_back(
            "rook: no " + side + " repertoire checkpoint is available");
        reply.exit_code = 66;
        return reply;
    }
    auto reply = open_lesson(*lesson, 0, "REHEARSE");
    reply.lines.emplace_back("OBJECT  " + command.object);
    reply.lines.emplace_back(
        "Answers are tested as decisions, not played as a game against ROOK.");
    return reply;
}

Reply TutorSession::on(const PrepareCommand& command) {
    constexpr std::string_view prefix = "opponent:";
    if (!command.object.starts_with(prefix) ||
        !valid_object_id(std::string_view(command.object).substr(prefix.size()))) {
        Reply reply;
        reply.diagnostics.emplace_back(
            "rook: prepare expects opponent:<lower-case-id>");
        reply.exit_code = 64;
        return reply;
    }
    const auto* lesson = lessons_.best_matching(
        learner_.ability_profile().ability, StudyMode::compete);
    if (lesson == nullptr) {
        Reply reply;
        reply.diagnostics.emplace_back(
            "rook: no competition checkpoint is available at this level");
        reply.exit_code = 66;
        return reply;
    }
    auto reply = open_lesson(*lesson, 0, "PREPARE");
    preparation_opponent_ = command.object.substr(prefix.size());
    record_trace("prepare", preparation_opponent_);
    SessionBookmark baseline;
    baseline.name = "preparation";
    baseline.at_unix = unix_time();
    baseline.values = {{"opponent", preparation_opponent_},
                       {"lesson", lesson->id},
                       {"revision", lesson->revision}};
    learner_.save_bookmark(std::move(baseline));
    save_bookmark();
    reply.lines.emplace_back("OPPONENT  " + preparation_opponent_);
    reply.lines.emplace_back(
        "BASELINE  preserved as blind calculation work for later comparison");
    reply.lines.emplace_back(
        "No dossier is fabricated without an imported opponent source.");
    return reply;
}

Reply TutorSession::on(const ResearchCommand& command) {
    Reply reply;
    if (command.object != "position:current") {
        reply.diagnostics.emplace_back(
            "rook: research currently expects position:current");
        reply.exit_code = 64;
        return reply;
    }
    if (checkpoint() == nullptr) {
        reply.diagnostics.emplace_back("rook: no current position to research");
        reply.exit_code = 64;
        return reply;
    }
    if (!attempted_) {
        reply.lines.emplace_back(
            "Research is withheld until commitment. Record candidates and commit first.");
        return reply;
    }
    if (checkpoint()->kind == "move" && !committed_move_.has_value()) {
        reply.lines.emplace_back(
            "Research is withheld until a legal move is committed.");
        return reply;
    }
    if (!analysis_.available()) {
        reply.diagnostics.emplace_back(
            "rook: analysis is disabled; frozen corpus evidence remains available");
        reply.exit_code = 69;
        return reply;
    }
    if (!analysis_id_.has_value() || !analysis_search_moves_.empty()) {
        analysis_.cancel();
        analysis_id_.reset();
        analysis_search_moves_.clear();
        preserved_analysis_request_id_.reset();
        preserved_analysis_.reset();
        const int depth = checkpoint()->engine_depth > 0
                              ? checkpoint()->engine_depth
                              : policy_.default_engine_depth;
        analysis_id_ = analysis_.submit(checkpoint_position().fen(), depth,
                                        policy_.default_multi_pv);
        save_bookmark();
    }
    append_analysis(reply);
    return reply;
}

Reply TutorSession::on(const ShowCommand&) {
    Reply reply;
    if (checkpoint() == nullptr) {
        reply.diagnostics.emplace_back("rook: no lesson is active");
        reply.exit_code = 64;
        return reply;
    }
    reply.redraw = true;
    return reply;
}

Reply TutorSession::on(const InspectCommand&) {
    Reply reply;
    if (checkpoint() == nullptr) {
        reply.diagnostics.emplace_back("rook: no lesson is active");
        reply.exit_code = 64;
        return reply;
    }
    reply.lines.emplace_back("OBSERVATION");
    reply.lines.emplace_back(checkpoint()->context.empty()
                                 ? "No additional corpus observation is stored."
                                 : checkpoint()->context);
    if (policy_.suggest_next_command) {
        reply.lines.emplace_back("NEXT  commit a move or use 'hint'");
    } else if (policy_.show_calculation_prompts) {
        reply.lines.emplace_back("TRACE  record candidates and a line before commitment");
    }
    return reply;
}

Reply TutorSession::on(const ConfidenceCommand& command) {
    Reply reply;
    if (checkpoint() == nullptr) {
        reply.diagnostics.emplace_back("rook: no lesson is active");
        reply.exit_code = 64;
        return reply;
    }
    unsigned value = 0;
    const auto parsed = std::from_chars(
        command.percentage.data(),
        command.percentage.data() + command.percentage.size(), value);
    if (parsed.ec != std::errc{} ||
        parsed.ptr != command.percentage.data() + command.percentage.size() ||
        value > 100U) {
        reply.diagnostics.emplace_back(
            "rook: confidence expects an integer from 0 to 100");
        reply.exit_code = 64;
        return reply;
    }
    if (correct_ || revealed_) {
        reply.lines.emplace_back(
            "Confidence must be stated before the next commitment.");
        return reply;
    }
    confidence_ = value;
    record_trace("confidence", command.percentage);
    save_bookmark();
    reply.lines.emplace_back("CONFIDENCE  " + std::to_string(value) +
                             " / 100 for the next commitment");
    return reply;
}

Reply TutorSession::on(const CandidateCommand& command) {
    Reply reply;
    if (checkpoint() == nullptr) {
        reply.diagnostics.emplace_back("rook: no lesson is active");
        reply.exit_code = 64;
        return reply;
    }
    if (checkpoint()->kind != "move") {
        reply.diagnostics.emplace_back(
            "rook: this checkpoint expects a plan, not a candidate move");
        reply.exit_code = 64;
        return reply;
    }
    if (correct_ || revealed_) {
        reply.lines.emplace_back(
            "The commitment is closed; use 'compare' or 'research' for post-commit work.");
        return reply;
    }
    const auto move = lower_case(command.move);
    try {
        static_cast<void>(checkpoint_position().parse_uci(move));
    } catch (const std::exception& error) {
        reply.diagnostics.emplace_back("rook: illegal candidate " + move + ": " +
                                       error.what());
        reply.exit_code = 65;
        return reply;
    }
    std::string response = move;
    if (command.reason.has_value()) {
        response += " -- " + *command.reason;
    }
    const bool assisted = attempted_;
    record_trace(assisted ? "candidate-assisted" : "candidate", response);
    candidate_move_ = move;
    reply.lines.emplace_back("CANDIDATE  " + move +
                             (assisted ? " recorded after feedback; assisted"
                                       : " recorded; not graded"));
    if (command.reason.has_value()) {
        reply.lines.emplace_back("REASON     " + *command.reason);
    }
    reply.redraw = true;
    save_bookmark();
    return reply;
}

Reply TutorSession::on(const LineCommand& command) {
    Reply reply;
    if (checkpoint() == nullptr) {
        reply.diagnostics.emplace_back("rook: no lesson is active");
        reply.exit_code = 64;
        return reply;
    }
    if (correct_ || revealed_) {
        reply.lines.emplace_back(
            "The commitment is closed; use 'compare' or 'research' for post-commit work.");
        return reply;
    }
    auto position = checkpoint_position();
    std::vector<std::string> normalised;
    normalised.reserve(command.moves.size());
    for (const auto& text : command.moves) {
        const auto move = lower_case(text);
        try {
            position = position.play_uci(move);
        } catch (const std::exception& error) {
            reply.diagnostics.emplace_back("rook: illegal calculated line at " +
                                           move + ": " + error.what());
            reply.exit_code = 65;
            return reply;
        }
        normalised.push_back(move);
    }
    const bool assisted = attempted_;
    record_trace(assisted ? "line-assisted" : "line", join(normalised));
    reply.lines.emplace_back("LINE  " + join(normalised));
    reply.lines.emplace_back(assisted
                                 ? "Calculated variation recorded after feedback; assisted."
                                 : "Calculated variation recorded; not graded.");
    return reply;
}

Reply TutorSession::on(const MoveCommand& command) {
    return submit("move", command.uci);
}

Reply TutorSession::on(const PlanCommand& command) {
    return submit("plan", command.text);
}

Reply TutorSession::on(const HintCommand&) {
    Reply reply;
    if (checkpoint() == nullptr) {
        reply.diagnostics.emplace_back("rook: no lesson is active");
        reply.exit_code = 64;
        return reply;
    }
    if (hint_level_ >= checkpoint()->hints.size()) {
        reply.lines.emplace_back("No further data-derived hints.");
        return reply;
    }
    reply.lines.emplace_back("HINT " + std::to_string(hint_level_ + 1) + "  " +
                             checkpoint()->hints[hint_level_]);
    record_trace("hint", checkpoint()->hints[hint_level_]);
    ++hint_level_;
    save_bookmark();
    return reply;
}

Reply TutorSession::on(const WhyCommand&) {
    Reply reply;
    if (checkpoint() == nullptr) {
        reply.diagnostics.emplace_back("rook: no lesson is active");
        reply.exit_code = 64;
        return reply;
    }
    if (!correct_) {
        reply.lines.emplace_back(
            "Solve the checkpoint before using 'why'; 'reveal' shows the answer without credit.");
        return reply;
    }
    reply.lines.emplace_back("EXPLANATION");
    reply.lines.emplace_back(checkpoint()->explanation);
    reply.lines.emplace_back("PRINCIPLE  " + checkpoint()->principle);
    explained_ = true;
    record_trace("explanation", checkpoint()->explanation);
    save_bookmark();
    return reply;
}

Reply TutorSession::on(const RevealCommand&) {
    Reply reply;
    if (lesson_ == nullptr || checkpoint() == nullptr) {
        reply.diagnostics.emplace_back("rook: no lesson is active");
        reply.exit_code = 64;
        return reply;
    }
    if (!attempted_) {
        Attempt attempt;
        attempt.at_unix = unix_time();
        attempt.lesson = lesson_->id;
        attempt.checkpoint = checkpoint()->id;
        attempt.content_revision = lesson_->revision;
        attempt.skill = checkpoint()->skill;
        attempt.evidence = review_session_ && review_due_
                               ? EvidenceKind::retention
                               : checkpoint()->evidence;
        attempt.transfer = checkpoint()->transfer;
        attempt.response = "revealed";
        attempt.success = false;
        attempt.hints = hint_level_;
        attempt.elapsed_milliseconds = elapsed_milliseconds();
        attempt.confidence.reset();
        learner_.record_attempt(std::move(attempt));
        attempted_ = true;
    }
    confidence_.reset();
    reply.lines.emplace_back("REVEALED  " + join(checkpoint()->accepted, ", "));
    reply.lines.emplace_back(checkpoint()->explanation);
    reply.lines.emplace_back("PRINCIPLE  " + checkpoint()->principle);
    revealed_ = true;
    explained_ = true;
    save_bookmark();
    return reply;
}

Reply TutorSession::on(const SourceCommand&) {
    Reply reply;
    if (lesson_ == nullptr || checkpoint() == nullptr) {
        reply.diagnostics.emplace_back("rook: no lesson is active");
        reply.exit_code = 64;
        return reply;
    }
    reply.lines.emplace_back("SOURCE      " + lesson_->source);
    reply.lines.emplace_back("CONTENT     rookdb version " +
                             std::to_string(lesson_->version));
    reply.lines.emplace_back("REVISION    " + lesson_->revision);
    reply.lines.emplace_back("AUTHOR      " + lesson_->author);
    reply.lines.emplace_back("REVIEWER    " + lesson_->reviewer);
    if (!lesson_->pgn.empty()) {
        reply.lines.emplace_back("PGN         " + lesson_->pgn);
    }
    if (!preparation_opponent_.empty()) {
        reply.lines.emplace_back("OPPONENT    " + preparation_opponent_);
    }
    reply.lines.emplace_back("ASSESSMENT  frozen native search / " +
                             std::string(evidence_kind_name(checkpoint()->evidence)) +
                             " / transfer:" +
                             std::string(transfer_distance_name(
                                 checkpoint()->transfer)));
    reply.lines.emplace_back("ANALYSER    " + analysis_.identity());
    return reply;
}

Reply TutorSession::on(const RememberCommand&) {
    Reply reply;
    if (lesson_ == nullptr || checkpoint() == nullptr) {
        reply.diagnostics.emplace_back("rook: no lesson is active");
        reply.exit_code = 64;
        return reply;
    }
    if (!correct_) {
        reply.lines.emplace_back("Solve the checkpoint before retaining the idea.");
        return reply;
    }
    if (!explained_) {
        reply.lines.emplace_back("Use 'why' before retaining the causal explanation.");
        return reply;
    }
    learner_.record_remember(lesson_->id, checkpoint()->id,
                             checkpoint()->skill, lesson_->revision);
    reply.lines.emplace_back(
        "Marked for retrieval; the successful attempt determines its due date.");
    return reply;
}

Reply TutorSession::on(const NextCommand&) {
    Reply reply;
    if (lesson_ == nullptr || checkpoint() == nullptr) {
        reply.diagnostics.emplace_back("rook: no lesson is active");
        reply.exit_code = 64;
        return reply;
    }
    if (!correct_ && !revealed_) {
        reply.lines.emplace_back(
            "Solve the checkpoint first. Use 'skip' to move on without credit.");
        return reply;
    }
    if (correct_ && !explained_) {
        reply.lines.emplace_back(
            "Use 'why' before moving on; the causal explanation is part of the lesson.");
        return reply;
    }
    if (committed_move_.has_value() && checkpoint()->ply < lesson_->moves.size() &&
        lower_case(*committed_move_) !=
            lower_case(lesson_->moves[checkpoint()->ply])) {
        reply.lines.emplace_back(
            "MODEL LINE  Your accepted alternative is retained; the walkthrough returns to " +
            lesson_->moves[checkpoint()->ply] + '.');
    }
    if (advance()) {
        reply.redraw = true;
    } else {
        reply.lines.emplace_back("LESSON COMPLETE");
        reply.lines.emplace_back(
            "Completion is not mastery; the concept remains scheduled for unfamiliar transfer.");
        lesson_ = nullptr;
        checkpoint_index_ = 0;
        reset_checkpoint();
        learner_.clear_bookmark("tutor");
    }
    return reply;
}

Reply TutorSession::on(const PreviousCommand&) {
    Reply reply;
    if (checkpoint() == nullptr) {
        reply.diagnostics.emplace_back("rook: no lesson is active");
        reply.exit_code = 64;
        return reply;
    }
    if (checkpoint_index_ == 0) {
        reply.lines.emplace_back("Already at the first checkpoint.");
        return reply;
    }
    --checkpoint_index_;
    reset_checkpoint();
    save_bookmark();
    reply.redraw = true;
    return reply;
}

Reply TutorSession::on(const SkipCommand&) {
    Reply reply;
    if (lesson_ == nullptr || checkpoint() == nullptr) {
        reply.diagnostics.emplace_back("rook: no lesson is active");
        reply.exit_code = 64;
        return reply;
    }
    if (correct_) {
        reply.lines.emplace_back(
            "The response has already earned evidence. Use 'why', then 'next'.");
        return reply;
    }
    if (!attempted_) {
        Attempt attempt;
        attempt.at_unix = unix_time();
        attempt.lesson = lesson_->id;
        attempt.checkpoint = checkpoint()->id;
        attempt.content_revision = lesson_->revision;
        attempt.skill = checkpoint()->skill;
        attempt.evidence = review_session_ && review_due_
                               ? EvidenceKind::retention
                               : checkpoint()->evidence;
        attempt.transfer = checkpoint()->transfer;
        attempt.response = "skipped";
        attempt.success = false;
        attempt.hints = hint_level_;
        attempt.elapsed_milliseconds = elapsed_milliseconds();
        attempt.confidence.reset();
        learner_.record_attempt(std::move(attempt));
    }
    if (advance()) {
        reply.redraw = true;
    } else {
        reply.lines.emplace_back("Lesson ended; the skipped concept remains due.");
        lesson_ = nullptr;
        checkpoint_index_ = 0;
        reset_checkpoint();
        learner_.clear_bookmark("tutor");
    }
    return reply;
}

Reply TutorSession::on(const StatusCommand&) {
    Reply reply;
    reply.lines.emplace_back("LEARNER  " +
                             std::string(ability_name(
                                 learner_.ability_profile().ability)));
    if (!preparation_opponent_.empty()) {
        reply.lines.emplace_back("BASELINE opponent:" +
                                 preparation_opponent_);
    }
    if (learner_.skills().empty()) {
        reply.lines.emplace_back("No learning evidence yet.");
        return reply;
    }
    for (const auto& [skill_name, state] : learner_.skills()) {
        reply.lines.emplace_back(skill_name + "  " +
                                 evidence_bar(state.overall_score()) + " " +
                                 percentage(state.overall_score()) + "  " +
                                 learner_.due_description(state.review));
        for (const auto kind : evidence_kinds) {
            const auto strength = state.dimension(kind).strength();
            reply.lines.emplace_back("    " +
                                     std::string(evidence_kind_name(kind)) +
                                     "  " + percentage(strength));
        }
    }
    return reply;
}

Reply TutorSession::on(const EngineCommand&) {
    Reply reply;
    reply.lines.emplace_back("CHESS TRUTH  " + analysis_.identity());
    const auto result = current_analysis();
    const bool failed = result.has_value() && result->error.has_value();
    reply.lines.emplace_back(
        std::string("STATUS       ") +
        (failed ? "failed"
                : (analysis_.available() ? "available" : "not connected")));
    reply.lines.emplace_back(
        "TEACHING     mined grandmaster decisions + frozen native analysis");
    reply.lines.emplace_back("ADAPTATION   six evidence dimensions + due queue");
    append_analysis(reply);
    return reply;
}

ViewModel TutorSession::view() const {
    ViewModel result;
    if (lesson_ == nullptr || checkpoint() == nullptr) {
        return result;
    }
    result.has_lesson = true;
    result.position = checkpoint_position();
    result.ability = learner_.ability_profile().ability;
    result.mode = lesson_->mode;
    result.lesson_id = lesson_->id;
    result.title = lesson_->title;
    result.subtitle = lesson_->subtitle;
    result.checkpoint_id = checkpoint()->id;
    result.prompt = checkpoint()->prompt;
    result.kind = checkpoint()->kind;
    result.evidence = review_session_ && review_due_
                          ? EvidenceKind::retention
                          : checkpoint()->evidence;
    result.transfer = checkpoint()->transfer;
    result.checkpoint_index = checkpoint_index_;
    result.checkpoint_count = lesson_->checkpoints.size();
    result.hint_level = hint_level_;
    result.hint_count = checkpoint()->hints.size();
    result.time_limit_seconds = checkpoint()->time_limit_seconds;
    result.evidence_strength = learner_.strength(checkpoint()->skill,
                                                 result.evidence);
    result.candidate_move = candidate_move_;
    result.analysis_requested = analysis_id_.has_value();
    result.analysis_pending =
        analysis_id_.has_value() && analysis_.busy(*analysis_id_);
    result.blind_review = review_session_;
    result.confidence = confidence_;

    if (!attempted_) {
        result.phase = "observe";
    } else if (revealed_) {
        result.phase = "revealed";
    } else if (!correct_) {
        result.phase = "refute";
    } else if (!explained_) {
        result.phase = "commit";
    } else {
        result.phase = "explain";
    }

    if (displayed_move_.has_value()) {
        try {
            result.position = result.position.play_uci(*displayed_move_);
            result.last_move = displayed_move_;
        } catch (const std::exception&) {
        }
    } else if (checkpoint()->ply > 0) {
        result.last_move = lesson_->moves[checkpoint()->ply - 1];
    }
    return result;
}

std::string TutorSession::prompt() const {
    if (lesson_ == nullptr || checkpoint() == nullptr) {
        return "rook> ";
    }
    if (review_session_) {
        return "rook[review/" + std::to_string(checkpoint_index_ + 1) + "/" +
               view().phase + "]> ";
    }
    return "rook[" + std::string(ability_name(
                           learner_.ability_profile().ability)) +
           "/" + lesson_->id + "/" + checkpoint()->id + "/" +
           view().phase + "]> ";
}

void TutorSession::save_bookmark() {
    if (lesson_ == nullptr || checkpoint() == nullptr) {
        return;
    }
    SessionBookmark bookmark;
    bookmark.name = "tutor";
    bookmark.at_unix = unix_time();
    bookmark.values = {
        {"lesson", lesson_->id},
        {"revision", lesson_->revision},
        {"checkpoint", std::to_string(checkpoint_index_)},
        {"hints", std::to_string(hint_level_)},
        {"attempted", attempted_ ? "1" : "0"},
        {"correct", correct_ ? "1" : "0"},
        {"explained", explained_ ? "1" : "0"},
        {"failed", failed_before_success_ ? "1" : "0"},
        {"revealed", revealed_ ? "1" : "0"},
        {"review", review_session_ ? "1" : "0"},
        {"review_due", review_due_ ? "1" : "0"},
        {"confidence", confidence_.has_value()
                           ? std::to_string(*confidence_)
                           : std::string{}},
        {"opponent", preparation_opponent_},
        {"committed", committed_move_.value_or("")},
        {"displayed", displayed_move_.value_or("")},
        {"candidate", candidate_move_.value_or("")},
        {"analysis", preserved_analysis_.value_or("")},
    };
    learner_.save_bookmark(std::move(bookmark));
}

void TutorSession::restore_bookmark() {
    if (const auto baseline = learner_.bookmark("preparation");
        baseline.has_value()) {
        const auto opponent = baseline->values.find("opponent");
        if (opponent != baseline->values.end() &&
            valid_object_id(opponent->second)) {
            preparation_opponent_ = opponent->second;
        }
    }
    const auto stored = learner_.bookmark("tutor");
    if (!stored.has_value()) {
        return;
    }
    const auto lesson_value = stored->values.find("lesson");
    const auto revision_value = stored->values.find("revision");
    const auto checkpoint_value = stored->values.find("checkpoint");
    if (lesson_value == stored->values.end() ||
        revision_value == stored->values.end() ||
        checkpoint_value == stored->values.end()) {
        learner_.clear_bookmark("tutor");
        return;
    }
    const auto* lesson = lessons_.find(lesson_value->second);
    const auto index = parse_size(checkpoint_value->second);
    if (lesson == nullptr || lesson->revision != revision_value->second ||
        !index.has_value() ||
        *index >= lesson->checkpoints.size()) {
        learner_.clear_bookmark("tutor");
        return;
    }
    lesson_ = lesson;
    checkpoint_index_ = *index;
    if (const auto found = stored->values.find("hints");
        found != stored->values.end()) {
        hint_level_ = parse_size(found->second).value_or(0);
        hint_level_ = std::min(hint_level_, checkpoint()->hints.size());
    }
    attempted_ = stored_true(stored->values, "attempted");
    correct_ = stored_true(stored->values, "correct");
    explained_ = stored_true(stored->values, "explained");
    failed_before_success_ = stored_true(stored->values, "failed");
    revealed_ = stored_true(stored->values, "revealed");
    review_session_ = stored_true(stored->values, "review");
    review_due_ = stored_true(stored->values, "review_due");
    const auto restore_optional = [&stored](const std::string_view key)
        -> std::optional<std::string> {
        const auto found = stored->values.find(std::string(key));
        if (found == stored->values.end() || found->second.empty()) {
            return std::nullopt;
        }
        return found->second;
    };
    committed_move_ = restore_optional("committed");
    displayed_move_ = restore_optional("displayed");
    candidate_move_ = restore_optional("candidate");
    preserved_analysis_ = restore_optional("analysis");
    preparation_opponent_ = restore_optional("opponent").value_or("");
    if (const auto stored_confidence = restore_optional("confidence");
        stored_confidence.has_value()) {
        const auto parsed = parse_size(*stored_confidence);
        if (parsed.has_value() && *parsed <= 100U) {
            confidence_ = static_cast<unsigned>(*parsed);
        }
    }
    checkpoint_started_ = std::chrono::steady_clock::now();
}

}  // namespace rook
