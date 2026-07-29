#include "rook/renderer.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <ostream>
#include <string>

namespace rook {

namespace {

std::string progress_bar(const double value) {
    constexpr int width = 12;
    const int filled = std::clamp(
        static_cast<int>(std::round(value * static_cast<double>(width))), 0,
        width);
    std::string result = "[";
    result.append(static_cast<std::size_t>(filled), '=');
    if (filled < width) {
        result.push_back('>');
        result.append(static_cast<std::size_t>(width - filled - 1), ' ');
    }
    result.push_back(']');
    return result;
}

}  // namespace

TerminalRenderer::TerminalRenderer(const bool ansi) : ansi_(ansi) {}

std::string TerminalRenderer::colour(const std::string_view code) const {
    if (!ansi_) {
        return {};
    }
    return "\x1b[" + std::string(code) + 'm';
}

void TerminalRenderer::banner(std::ostream& output) const {
    output << colour("38;5;214")
           << "ROOK/1.0  //  A COMMAND-DRIVEN CHESS TEACHING INSTRUMENT"
           << colour("0") << '\n'
           << "Type 'learn' for guided work, 'lessons' for the catalogue, or "
              "'help'.\n"
           << "Chess truth is withheld until commitment. ROOK is a teacher, "
              "not an opponent.\n\n";
}

void TerminalRenderer::draw(const ViewModel& view,
                            std::ostream& output) const {
    if (!view.has_lesson) {
        return;
    }

    output << '\n' << colour("38;5;214") << "ROOK // "
           << (view.blind_review ? "blind retrieval" : view.title)
           << colour("0") << '\n';
    output << colour("38;5;109") << "CHECKPOINT "
           << (view.checkpoint_index + 1) << '/' << view.checkpoint_count
           << "  //  "
           << (view.blind_review ? "retrieval" : view.checkpoint_id)
           << "  //  " << view.phase
           << colour("0") << '\n';
    output << "PROFILE    " << ability_name(view.ability) << " / "
           << study_mode_name(view.mode) << '\n';
    output << "TURN       "
           << (view.position.side_to_move() == Colour::white ? "White" : "Black")
           << '\n';
    if (view.last_move.has_value()) {
        output << "LAST MOVE  " << *view.last_move << '\n';
    }
    if (view.candidate_move.has_value()) {
        output << "CANDIDATE  " << *view.candidate_move << "  (ghost; ungraded)\n";
    }
    output << "EVIDENCE   " << progress_bar(view.evidence_strength) << ' '
           << static_cast<int>(std::round(view.evidence_strength * 100.0))
           << "%  " << evidence_kind_name(view.evidence) << '\n';
    output << "TRANSFER   " << transfer_distance_name(view.transfer) << '\n';
    output << "HINTS      " << view.hint_level << '/' << view.hint_count << '\n';
    if (view.time_limit_seconds != 0) {
        output << "TIME LIMIT " << view.time_limit_seconds << "s\n";
    }
    if (view.confidence.has_value()) {
        output << "CONFIDENCE " << *view.confidence << " / 100\n";
    }
    if (view.analysis_pending) {
        output << "ANALYSIS   pending asynchronously\n";
    }
    output << '\n' << colour("38;5;214") << "QUESTION   " << colour("0")
           << view.prompt << '\n';
    output << "COMMIT     " << view.kind << " <answer>\n\n";
}

void TerminalRenderer::clear(std::ostream& output) const {
    if (ansi_) {
        output << "\x1b[2J\x1b[H";
    } else {
        output << '\n';
    }
}

}  // namespace rook
