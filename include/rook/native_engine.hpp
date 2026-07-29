#pragma once

#include "rook/analyser.hpp"
#include "rook/position.hpp"

#include <cstdint>
#include <stop_token>
#include <string>

namespace rook {

struct NativeEngineLimits final {
    int maximum_depth = 4;
    std::uint64_t maximum_nodes = 100'000;

    friend bool operator==(const NativeEngineLimits&,
                           const NativeEngineLimits&) = default;
};

struct NativeEvaluation final {
    int material = 0;
    int piece_square = 0;
    int mobility = 0;
    int king_safety = 0;
    int total = 0;

    friend bool operator==(const NativeEvaluation&,
                           const NativeEvaluation&) = default;
};

struct NativeSearchProvenance final {
    std::string engine;
    std::string algorithm;
    NativeEngineLimits limits;
    int requested_depth = 0;
    int target_depth = 0;
    int completed_depth = 0;
    std::uint64_t nodes = 0;
    bool node_limit_reached = false;
    bool cancelled = false;

    friend bool operator==(const NativeSearchProvenance&,
                           const NativeSearchProvenance&) = default;
};

struct NativeSearchResult final {
    AnalysisResult analysis;
    NativeSearchProvenance provenance;
};

class NativeEngine final : public Analyser {
  public:
    explicit NativeEngine(NativeEngineLimits limits = {});

    [[nodiscard]] bool available() const noexcept override;
    [[nodiscard]] std::string identity() const override;
    [[nodiscard]] AnalysisResult analyse(
        const AnalysisRequest& request,
        std::stop_token stop_token) override;

    [[nodiscard]] NativeSearchResult search(
        const AnalysisRequest& request,
        std::stop_token stop_token = {}) const;
    [[nodiscard]] NativeEvaluation evaluate(const Position& position) const;
    [[nodiscard]] NativeEngineLimits limits() const noexcept;

  private:
    NativeEngineLimits limits_;
};

}  // namespace rook
