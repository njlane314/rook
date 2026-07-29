#pragma once

#include "rook/ability.hpp"
#include "rook/analyser.hpp"
#include "rook/command.hpp"
#include "rook/learner.hpp"
#include "rook/lesson.hpp"
#include "rook/position.hpp"

#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rook {

struct ViewModel {
    bool has_lesson = false;
    Position position;
    Ability ability = Ability::developing;
    StudyMode mode = StudyMode::learn;
    std::string lesson_id;
    std::string title;
    std::string subtitle;
    std::string checkpoint_id;
    std::string phase;
    std::string prompt;
    std::string kind;
    EvidenceKind evidence = EvidenceKind::recognition;
    TransferDistance transfer = TransferDistance::source;
    std::optional<std::string> last_move;
    std::optional<std::string> candidate_move;
    std::size_t checkpoint_index = 0;
    std::size_t checkpoint_count = 0;
    std::size_t hint_level = 0;
    std::size_t hint_count = 0;
    unsigned time_limit_seconds = 0;
    double evidence_strength = 0.0;
    bool analysis_requested = false;
    bool analysis_pending = false;
    bool blind_review = false;
    std::optional<unsigned> confidence;
};

struct Reply {
    std::vector<std::string> lines;
    std::vector<std::string> diagnostics;
    bool redraw = false;
    bool clear = false;
    bool quit = false;
    int exit_code = 0;
};

class TutorSession final {
  public:
    TutorSession(const LessonStore& lessons,
                 LearnerModel& learner,
                 AnalysisWorker& analysis);

    [[nodiscard]] Reply dispatch(std::string_view input);
    [[nodiscard]] Reply handle(const Command& command);
    [[nodiscard]] ViewModel view() const;
    [[nodiscard]] std::string prompt() const;

  private:
    const LessonStore& lessons_;
    LearnerModel& learner_;
    AnalysisWorker& analysis_;
    TeachingPolicy policy_;
    const Lesson* lesson_ = nullptr;
    std::size_t checkpoint_index_ = 0;
    std::size_t hint_level_ = 0;
    bool attempted_ = false;
    bool correct_ = false;
    bool explained_ = false;
    bool failed_before_success_ = false;
    bool revealed_ = false;
    bool review_session_ = false;
    bool review_due_ = false;
    std::optional<unsigned> confidence_;
    std::string preparation_opponent_;
    std::optional<std::string> committed_move_;
    std::optional<std::string> displayed_move_;
    std::optional<std::string> candidate_move_;
    std::vector<std::string> analysis_search_moves_;
    std::optional<std::uint64_t> analysis_id_;
    std::optional<std::uint64_t> preserved_analysis_request_id_;
    std::optional<std::string> preserved_analysis_;
    std::chrono::steady_clock::time_point checkpoint_started_;

    [[nodiscard]] const Checkpoint* checkpoint() const;
    [[nodiscard]] Position checkpoint_position() const;
    [[nodiscard]] Reply submit(std::string_view kind, std::string response);
    [[nodiscard]] Reply open_lesson(const Lesson& lesson,
                                    std::size_t checkpoint_index,
                                    std::string_view heading);
    [[nodiscard]] const Lesson* lesson_for_skill(std::string_view skill,
                                                std::size_t* checkpoint_index,
                                                bool limit_to_ability = true)
        const;
    [[nodiscard]] std::optional<AnalysisResult> current_analysis() const;
    void append_analysis(Reply& reply);

    void start_analysis();
    void reset_checkpoint();
    bool advance();
    void save_bookmark();
    void restore_bookmark();
    void record_trace(std::string kind, std::string response);
    [[nodiscard]] std::uint64_t elapsed_milliseconds() const;

    [[nodiscard]] Reply on(const HelpCommand& command);
    [[nodiscard]] Reply on(const QuitCommand& command);
    [[nodiscard]] Reply on(const ClearCommand& command);
    [[nodiscard]] Reply on(const LessonsCommand& command);
    [[nodiscard]] Reply on(const LevelsCommand& command);
    [[nodiscard]] Reply on(const LevelCommand& command);
    [[nodiscard]] Reply on(const LearnCommand& command);
    [[nodiscard]] Reply on(const StudyCommand& command);
    [[nodiscard]] Reply on(const ReviewCommand& command);
    [[nodiscard]] Reply on(const PractiseCommand& command);
    [[nodiscard]] Reply on(const CompareCommand& command);
    [[nodiscard]] Reply on(const RehearseCommand& command);
    [[nodiscard]] Reply on(const PrepareCommand& command);
    [[nodiscard]] Reply on(const ResearchCommand& command);
    [[nodiscard]] Reply on(const ShowCommand& command);
    [[nodiscard]] Reply on(const InspectCommand& command);
    [[nodiscard]] Reply on(const ConfidenceCommand& command);
    [[nodiscard]] Reply on(const CandidateCommand& command);
    [[nodiscard]] Reply on(const LineCommand& command);
    [[nodiscard]] Reply on(const MoveCommand& command);
    [[nodiscard]] Reply on(const PlanCommand& command);
    [[nodiscard]] Reply on(const HintCommand& command);
    [[nodiscard]] Reply on(const WhyCommand& command);
    [[nodiscard]] Reply on(const RevealCommand& command);
    [[nodiscard]] Reply on(const SourceCommand& command);
    [[nodiscard]] Reply on(const RememberCommand& command);
    [[nodiscard]] Reply on(const NextCommand& command);
    [[nodiscard]] Reply on(const PreviousCommand& command);
    [[nodiscard]] Reply on(const SkipCommand& command);
    [[nodiscard]] Reply on(const StatusCommand& command);
    [[nodiscard]] Reply on(const EngineCommand& command);
};

}  // namespace rook
