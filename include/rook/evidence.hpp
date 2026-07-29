#pragma once

#include <optional>
#include <string_view>

namespace rook {

enum class EvidenceKind {
    recognition,
    explanation,
    calculation,
    execution,
    transfer,
    retention,
};

enum class TransferDistance {
    source,
    near,
    far,
};

[[nodiscard]] std::optional<EvidenceKind> parse_evidence_kind(
    std::string_view text);
[[nodiscard]] std::string_view evidence_kind_name(EvidenceKind kind) noexcept;

[[nodiscard]] std::optional<TransferDistance> parse_transfer_distance(
    std::string_view text);
[[nodiscard]] std::string_view transfer_distance_name(
    TransferDistance distance) noexcept;

}  // namespace rook
