#pragma once

#include "rook/ability.hpp"
#include "rook/analyser.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <string>
#include <string_view>
#include <vector>

namespace rook {

struct CorpusMove final {
    std::string uci;
    std::uint64_t count = 0;

    friend bool operator==(const CorpusMove&, const CorpusMove&) = default;
};

struct CorpusSearch final {
    std::string engine;
    std::string algorithm;
    int requested_depth = 0;
    int completed_depth = 0;
    int multi_pv = 0;
    std::uint64_t nodes = 0;
    std::uint64_t node_limit = 0;
    bool node_limit_reached = false;

    friend bool operator==(const CorpusSearch&, const CorpusSearch&) = default;
};

struct CorpusPosition final {
    std::string id;
    std::string fen;
    std::string played_move;
    std::string white;
    std::string black;
    int white_rating = 0;
    int black_rating = 0;
    std::string event;
    std::string date;
    std::string round;
    std::string game_url;
    std::size_t ply = 0;
    std::uint64_t occurrences = 0;
    Ability ability = Ability::developing;
    std::vector<CorpusMove> continuations;
    CorpusSearch search;
    std::vector<AnalysisLine> analysis;
};

class CorpusDatabase final {
  public:
    static constexpr unsigned format_version = 1;

    std::string source;
    std::string licence;
    std::string generator = "rook-mine/1";
    std::vector<CorpusPosition> positions;

    void write(std::ostream& output) const;
    [[nodiscard]] static CorpusDatabase read(std::istream& input);
    [[nodiscard]] static CorpusDatabase load(
        const std::filesystem::path& path);
};

struct CorpusMiningOptions final {
    int minimum_rating = 2'500;
    std::size_t minimum_ply = 12;
    std::size_t maximum_ply = 100;
    std::size_t stride = 4;
    std::size_t maximum_games = 0;
    std::size_t maximum_positions = 4'096;
    bool accept_gm_titles = true;
    std::string source;
    std::string licence =
        "https://creativecommons.org/licenses/by-sa/4.0/";
};

struct CorpusMiningStats final {
    std::uint64_t games_seen = 0;
    std::uint64_t games_accepted = 0;
    std::uint64_t games_filtered = 0;
    std::uint64_t games_rejected = 0;
    std::uint64_t positions_seen = 0;
    std::uint64_t positions_retained = 0;
};

using CorpusDiagnostic =
    std::function<void(std::uint64_t game_number, std::string_view message)>;

class PgnCorpusMiner final {
  public:
    explicit PgnCorpusMiner(CorpusMiningOptions options = {});

    [[nodiscard]] CorpusMiningStats mine(
        std::istream& input,
        CorpusDiagnostic diagnostic = {});
    [[nodiscard]] CorpusDatabase database() const;

  private:
    CorpusMiningOptions options_;
    std::vector<CorpusPosition> positions_;
    std::size_t retained_bytes_ = 0;
};

[[nodiscard]] std::string corpus_position_id(std::string_view position_key);
[[nodiscard]] std::string corpus_content_revision(
    const CorpusPosition& position,
    std::string_view source,
    std::string_view licence,
    std::string_view generator);

}  // namespace rook
