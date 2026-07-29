#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace rook {

enum class ScoreKind {
    unknown,
    centipawns,
    mate,
};

struct AnalysisScore {
    ScoreKind kind = ScoreKind::unknown;
    int value = 0;

    [[nodiscard]] std::string text() const;
};

struct AnalysisLine {
    int rank = 1;
    int depth = 0;
    AnalysisScore score;
    std::vector<std::string> moves;
};

struct AnalysisRequest {
    std::uint64_t id = 0;
    std::uint64_t position_hash = 0;
    std::string fen;
    std::vector<std::string> search_moves;
    int depth = 16;
    int multi_pv = 3;
};

struct AnalysisResult {
    AnalysisRequest request;
    std::string engine;
    std::vector<AnalysisLine> lines;
    std::string best_move;
    bool cancelled = false;
    std::optional<std::string> error;
};

class Analyser {
  public:
    virtual ~Analyser() = default;

    [[nodiscard]] virtual bool available() const noexcept = 0;
    [[nodiscard]] virtual std::string identity() const = 0;
    [[nodiscard]] virtual AnalysisResult analyse(
        const AnalysisRequest& request,
        std::stop_token stop_token) = 0;
};

class NullAnalyser final : public Analyser {
  public:
    [[nodiscard]] bool available() const noexcept override;
    [[nodiscard]] std::string identity() const override;
    [[nodiscard]] AnalysisResult analyse(
        const AnalysisRequest& request,
        std::stop_token stop_token) override;
};

class UciAnalyser final : public Analyser {
  public:
    explicit UciAnalyser(
        std::string engine_path,
        std::chrono::milliseconds timeout = std::chrono::seconds(30));

    [[nodiscard]] bool available() const noexcept override;
    [[nodiscard]] std::string identity() const override;
    [[nodiscard]] AnalysisResult analyse(
        const AnalysisRequest& request,
        std::stop_token stop_token) override;

  private:
    std::string engine_path_;
    std::chrono::milliseconds timeout_;
};

class AnalysisWorker final {
  public:
    explicit AnalysisWorker(std::unique_ptr<Analyser> analyser);
    ~AnalysisWorker();

    AnalysisWorker(const AnalysisWorker&) = delete;
    AnalysisWorker& operator=(const AnalysisWorker&) = delete;

    [[nodiscard]] bool available() const noexcept;
    [[nodiscard]] const std::string& identity() const noexcept;
    [[nodiscard]] std::uint64_t submit(std::string fen,
                                       int depth,
                                       int multi_pv,
                                       std::vector<std::string> search_moves = {});
    [[nodiscard]] std::optional<AnalysisResult> poll(
        std::uint64_t request_id) const;
    [[nodiscard]] bool busy(std::uint64_t request_id) const;
    void cancel();

  private:
    struct State;

    std::unique_ptr<Analyser> analyser_;
    std::unique_ptr<State> state_;
    bool available_ = false;
    std::string identity_;
    std::jthread worker_;

    void run(std::stop_token stop_token);
};

[[nodiscard]] std::uint64_t position_hash(std::string_view fen) noexcept;

}  // namespace rook
