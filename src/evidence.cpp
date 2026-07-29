#include "rook/evidence.hpp"

namespace rook {

std::optional<EvidenceKind> parse_evidence_kind(const std::string_view text) {
    if (text == "recognition") {
        return EvidenceKind::recognition;
    }
    if (text == "explanation") {
        return EvidenceKind::explanation;
    }
    if (text == "calculation") {
        return EvidenceKind::calculation;
    }
    if (text == "execution") {
        return EvidenceKind::execution;
    }
    if (text == "transfer") {
        return EvidenceKind::transfer;
    }
    if (text == "retention" || text == "delayed-retention") {
        return EvidenceKind::retention;
    }
    return std::nullopt;
}

std::string_view evidence_kind_name(const EvidenceKind kind) noexcept {
    switch (kind) {
        case EvidenceKind::recognition:
            return "recognition";
        case EvidenceKind::explanation:
            return "explanation";
        case EvidenceKind::calculation:
            return "calculation";
        case EvidenceKind::execution:
            return "execution";
        case EvidenceKind::transfer:
            return "transfer";
        case EvidenceKind::retention:
            return "retention";
    }
    return "recognition";
}

std::optional<TransferDistance> parse_transfer_distance(
    const std::string_view text) {
    if (text == "source") {
        return TransferDistance::source;
    }
    if (text == "near") {
        return TransferDistance::near;
    }
    if (text == "far") {
        return TransferDistance::far;
    }
    return std::nullopt;
}

std::string_view transfer_distance_name(
    const TransferDistance distance) noexcept {
    switch (distance) {
        case TransferDistance::source:
            return "source";
        case TransferDistance::near:
            return "near";
        case TransferDistance::far:
            return "far";
    }
    return "source";
}

}  // namespace rook
