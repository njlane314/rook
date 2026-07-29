#pragma once

#include "rook/ability.hpp"
#include "rook/evidence.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rook {

inline constexpr std::size_t evidence_dimension_count = 6;

struct EvidenceState {
    std::uint64_t attempts = 0;
    std::uint64_t successes = 0;
    std::uint64_t hinted_successes = 0;
    std::uint64_t total_elapsed_milliseconds = 0;
    std::uint64_t confidence_total = 0;
    std::uint64_t confidence_samples = 0;
    std::uint64_t overconfident_failures = 0;
    std::uint32_t streak = 0;
    std::uint16_t strength_per_mille = 0;
    std::int64_t last_attempt_unix = 0;

    [[nodiscard]] double strength() const noexcept;
    [[nodiscard]] std::optional<double> average_confidence() const noexcept;

    bool operator==(const EvidenceState&) const = default;
};

struct ReviewMetadata {
    std::uint64_t reviews = 0;
    std::uint32_t interval_days = 0;
    std::int64_t last_review_unix = 0;
    std::int64_t due_unix = 0;

    bool operator==(const ReviewMetadata&) const = default;
};

struct SkillState {
    std::array<EvidenceState, evidence_dimension_count> dimensions{};
    ReviewMetadata review;

    [[nodiscard]] const EvidenceState& dimension(EvidenceKind kind) const noexcept;
    [[nodiscard]] EvidenceState& dimension(EvidenceKind kind) noexcept;
    [[nodiscard]] EvidenceKind weakest_dimension() const noexcept;
    [[nodiscard]] double overall_score() const noexcept;

    bool operator==(const SkillState&) const = default;
};

struct Attempt {
    std::int64_t at_unix = 0;
    std::string lesson;
    std::string checkpoint;
    std::string content_revision;
    std::string skill;
    EvidenceKind evidence = EvidenceKind::recognition;
    TransferDistance transfer = TransferDistance::source;
    std::string response;
    bool success = false;
    std::uint64_t hints = 0;
    bool retry_assisted = false;
    bool timed_out = false;
    std::uint64_t elapsed_milliseconds = 0;
    std::optional<unsigned> confidence;

    bool operator==(const Attempt&) const = default;
};

struct DecisionTrace {
    std::int64_t at_unix = 0;
    std::string kind;
    std::string lesson;
    std::string checkpoint;
    std::string content_revision;
    std::string skill;
    EvidenceKind evidence = EvidenceKind::recognition;
    TransferDistance transfer = TransferDistance::source;
    std::string response;
    std::uint64_t hints = 0;
    std::uint64_t elapsed_milliseconds = 0;
    std::optional<unsigned> confidence;

    bool operator==(const DecisionTrace&) const = default;
};

struct AbilityProfile {
    Ability ability = Ability::beginner;
    std::uint64_t revision = 0;
    std::int64_t updated_unix = 0;

    bool operator==(const AbilityProfile&) const = default;
};

struct SessionBookmark {
    std::string name;
    std::map<std::string, std::string> values;
    std::int64_t at_unix = 0;

    bool operator==(const SessionBookmark&) const = default;
};

struct ReviewItem {
    std::string skill;
    EvidenceKind weakest = EvidenceKind::recognition;
    std::uint16_t weakest_strength_per_mille = 0;
    std::uint16_t overall_score_per_mille = 0;
    std::int64_t due_unix = 0;
    bool due = false;

    bool operator==(const ReviewItem&) const = default;
};

class LearnerModel {
  public:
    using Clock = std::function<std::int64_t()>;

    explicit LearnerModel(std::filesystem::path projection_path,
                          Clock clock = {});

    void record_attempt(Attempt attempt);
    void record_trace(DecisionTrace trace);
    void record_remember(std::string_view lesson,
                         std::string_view checkpoint,
                         std::string_view skill,
                         std::string_view content_revision);

    void set_ability(Ability ability);
    [[nodiscard]] const AbilityProfile& ability_profile() const noexcept;

    void save_bookmark(SessionBookmark bookmark);
    void clear_bookmark(std::string_view name);
    [[nodiscard]] std::optional<SessionBookmark> bookmark(
        std::string_view name) const;
    [[nodiscard]] const std::map<std::string, SessionBookmark>& bookmarks()
        const noexcept;

    [[nodiscard]] const SkillState* skill(std::string_view name) const noexcept;
    [[nodiscard]] const std::map<std::string, SkillState>& skills() const noexcept;
    [[nodiscard]] double overall_score(std::string_view skill) const noexcept;
    [[nodiscard]] double strength(std::string_view skill,
                                  EvidenceKind evidence) const noexcept;

    [[nodiscard]] const std::vector<Attempt>& attempts() const noexcept;
    [[nodiscard]] const std::vector<DecisionTrace>& decision_traces()
        const noexcept;

    // Due items precede future items; ties use due time, weakness, then skill.
    [[nodiscard]] std::vector<ReviewItem> review_queue() const;
    [[nodiscard]] std::vector<ReviewItem> review_queue(
        std::int64_t at_unix) const;
    [[nodiscard]] std::vector<ReviewItem> due_reviews() const;
    [[nodiscard]] std::vector<ReviewItem> due_reviews(
        std::int64_t at_unix) const;
    // Weak ordering is overall score, weakest dimension, then skill.
    [[nodiscard]] std::vector<ReviewItem> weak_skills() const;

    [[nodiscard]] std::string due_description(const ReviewMetadata& review) const;
    [[nodiscard]] std::string due_description(const ReviewMetadata& review,
                                              std::int64_t at_unix) const;

    [[nodiscard]] const std::filesystem::path& projection_path() const noexcept;
    [[nodiscard]] const std::filesystem::path& events_path() const noexcept;
    void rebuild_projection() const;

  private:
    std::filesystem::path projection_path_;
    std::filesystem::path events_path_;
    Clock clock_;
    std::map<std::string, SkillState> skills_;
    std::vector<Attempt> attempts_;
    std::vector<DecisionTrace> decision_traces_;
    AbilityProfile ability_profile_;
    std::map<std::string, SessionBookmark> bookmarks_;
    std::uint64_t next_sequence_ = 1;
    std::uintmax_t event_bytes_ = 0;

    [[nodiscard]] std::int64_t now_unix() const;
    void load_events();
    void append_record(std::string_view record);
    void save_projection() const;
    void apply_attempt(const Attempt& attempt);
    void apply_trace(const DecisionTrace& trace);
    void refresh_review(SkillState& state, const Attempt& attempt);
};

}  // namespace rook
