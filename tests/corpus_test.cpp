#include "rook/corpus.hpp"

#include <iostream>
#include <sstream>
#include <string>

namespace {

class Suite final {
  public:
    void check(const bool condition, const std::string& message) {
        ++checks_;
        if (!condition) {
            ++failures_;
            std::cerr << "not ok " << checks_ << " - " << message << '\n';
        }
    }

    template <typename Function>
    void rejects(Function&& function, const std::string& message) {
        try {
            function();
            check(false, message);
        } catch (const std::exception&) {
            check(true, message);
        }
    }

    int finish() const {
        if (failures_ != 0) {
            std::cerr << failures_ << " of " << checks_ << " checks failed\n";
            return 1;
        }
        std::cout << "corpus tests passed (" << checks_ << " checks)\n";
        return 0;
    }

  private:
    int checks_ = 0;
    int failures_ = 0;
};

constexpr std::string_view games = R"PGN([Event "GM game"]
[Site "Test"]
[Date "2026.01.01"]
[Round "1"]
[White "Alpha"]
[Black "Beta"]
[WhiteElo "2600"]
[BlackElo "2550"]
[WhiteTitle "GM"]
[BlackTitle "GM"]
[Result "1-0"]
[GameURL "https://example.test/one"]

1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 1-0

[Event "Second GM game"]
[Site "Test"]
[Date "2026.01.03"]
[Round "3"]
[White "Epsilon"]
[Black "Zeta"]
[WhiteElo "2650"]
[BlackElo "2620"]
[WhiteTitle "GM"]
[BlackTitle "GM"]
[Result "1/2-1/2"]
[GameURL "https://example.test/two"]

1. d4 d5 2. c4 e6 3. Nc3 Nf6 1/2-1/2

[Event "Filtered game"]
[Site "Test"]
[Date "2026.01.02"]
[Round "2"]
[White "Gamma"]
[Black "Delta"]
[WhiteElo "2100"]
[BlackElo "2050"]
[Result "0-1"]

1. d4 d5 2. c4 e6 0-1

[Event "Broken game"]
[White "Broken"]
[Black "Input"]
[WhiteTitle "GM"]
[BlackTitle "GM"]
[Result "*"]

1. e4 e9 *
)PGN";

int run() {
    Suite suite;
    rook::CorpusMiningOptions options;
    options.source = "https://database.lichess.org/#broadcasts";
    options.minimum_ply = 0;
    options.maximum_ply = 6;
    options.stride = 1;
    rook::PgnCorpusMiner miner(options);
    std::istringstream input{std::string(games)};
    int diagnostics = 0;
    const auto stats = miner.mine(
        input, [&](const std::uint64_t, const std::string_view) {
            ++diagnostics;
        });
    suite.check(stats.games_seen == 4 && stats.games_accepted == 2 &&
                    stats.games_filtered == 1 && stats.games_rejected == 1,
                "streaming import accepts, filters, and quarantines games");
    suite.check(diagnostics == 1, "malformed game produces one diagnostic");

    std::ostringstream oversized_pgn;
    oversized_pgn << "[Event \"Oversized\"]\n[White \"A\"]\n"
                     "[Black \"B\"]\n[WhiteTitle \"GM\"]\n"
                     "[BlackTitle \"GM\"]\n[Result \"*\"]\n\n1. e4 ";
    const std::string comment_line = "{" + std::string(1'020, 'x') + "}\n";
    for (int line = 0; line < 8'300; ++line) {
        oversized_pgn << comment_line;
    }
    oversized_pgn << games;
    rook::PgnCorpusMiner recovering(options);
    std::istringstream recovery_input{oversized_pgn.str()};
    int recovery_diagnostics = 0;
    const auto recovery_stats = recovering.mine(
        recovery_input, [&](const std::uint64_t, const std::string_view) {
            ++recovery_diagnostics;
        });
    suite.check(recovery_stats.games_accepted == 2,
                "streaming resumes after an oversized quarantined game");
    suite.check(recovery_stats.games_rejected == 2,
                "oversized and malformed games are counted once each");
    suite.check(recovery_diagnostics == 2,
                "quarantined games produce one bounded diagnostic each");

    std::string oversized_line =
        "[Event \"Long line\"]\n[White \"A\"]\n[Black \"B\"]\n\n{";
    oversized_line.append(1U * 1'024U * 1'024U + 10U, 'x');
    oversized_line += "}\n";
    oversized_line += games;
    rook::PgnCorpusMiner line_recovery(options);
    std::istringstream line_input{oversized_line};
    const auto line_stats = line_recovery.mine(line_input);
    suite.check(line_stats.games_accepted == 2 &&
                    line_stats.games_rejected == 2,
                "an overlong PGN line is discarded without losing later games");

    std::string oversized_metadata =
        "[Event \"" + std::string(4U * 1'024U + 1U, 'x') +
        "\"]\n[White \"A\"]\n[Black \"B\"]\n"
        "[WhiteTitle \"GM\"]\n[BlackTitle \"GM\"]\n"
        "[Result \"1-0\"]\n\n"
        "1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 1-0\n\n" +
        std::string(games);
    rook::PgnCorpusMiner metadata_recovery(options);
    std::istringstream metadata_input{oversized_metadata};
    int metadata_diagnostics = 0;
    const auto metadata_stats = metadata_recovery.mine(
        metadata_input, [&](const std::uint64_t, const std::string_view) {
            ++metadata_diagnostics;
        });
    suite.check(metadata_stats.games_accepted == 2 &&
                    metadata_stats.games_rejected == 2,
                "oversized retained metadata is quarantined before sampling");
    suite.check(metadata_recovery.database().positions.size() == 11,
                "metadata quarantine leaves no partial retained positions");
    suite.check(metadata_diagnostics == 2,
                "metadata quarantine resumes at the following game");

    auto database = miner.database();
    suite.check(database.positions.size() == 11,
                "equal positions are deduplicated across retained games");
    suite.check(database.positions.front().played_move == "e2e4" &&
                    database.positions.front().white == "Alpha" &&
                    database.positions.front().black == "Beta",
                "position retains move and player provenance");
    suite.check(database.positions.front().id.starts_with("gm-") &&
                    database.positions.front().occurrences == 2 &&
                    database.positions.front().continuations.size() == 2,
                "position receives a stable identifier and move frequencies");

    for (auto& position : database.positions) {
        rook::AnalysisLine fallback;
        fallback.rank = 1;
        fallback.depth = 0;
        fallback.score = {rook::ScoreKind::centipawns, 0};
        fallback.moves = {position.played_move};
        position.search.engine = "test engine";
        position.search.algorithm = "static fallback";
        position.search.requested_depth = 1;
        position.search.completed_depth = 0;
        position.search.multi_pv = 1;
        position.search.nodes = 1;
        position.search.node_limit = 1;
        position.search.node_limit_reached = true;
        position.analysis.push_back(std::move(fallback));
    }

    auto contradictory = database;
    auto& contradictory_position = contradictory.positions.front();
    contradictory_position.analysis.front().score.value = -1'000;
    rook::AnalysisLine contradictory_second =
        contradictory_position.analysis.front();
    contradictory_second.rank = 2;
    contradictory_second.score.value = 1'000;
    contradictory_second.moves.front() =
        contradictory_position.continuations.at(1).uci;
    contradictory_position.search.multi_pv = 2;
    contradictory_position.analysis.push_back(
        std::move(contradictory_second));
    suite.rejects(
        [&] {
            std::ostringstream output;
            contradictory.write(output);
        },
        "analysis scores cannot contradict their declared ranks");

    std::ostringstream encoded;
    database.write(encoded);
    std::istringstream encoded_input(encoded.str());
    const auto decoded = rook::CorpusDatabase::read(encoded_input);
    suite.check(decoded.source == database.source &&
                    decoded.licence == database.licence,
                "database round-trip preserves corpus metadata");
    suite.check(decoded.positions.size() == database.positions.size() &&
                    decoded.positions.front().id == database.positions.front().id &&
                    decoded.positions.front().fen == database.positions.front().fen,
                "database round-trip preserves position identity");
    suite.check(decoded.positions.front().continuations.size() == 2 &&
                    decoded.positions.front().continuations[0].count == 1 &&
                    decoded.positions.front().continuations[1].count == 1,
                "database round-trip preserves continuation frequencies");
    suite.check(decoded.positions.front().search ==
                    database.positions.front().search,
                "database round-trip preserves search provenance");
    suite.check(decoded.positions.front().analysis.front().depth == 0,
                "database round-trip preserves bounded fallback analysis");
    const auto revision = rook::corpus_content_revision(
        database.positions.front(), database.source, database.licence,
        database.generator);
    suite.check(revision == rook::corpus_content_revision(
                                decoded.positions.front(), decoded.source,
                                decoded.licence, decoded.generator),
                "content revision is stable across database round-trip");
    auto changed = decoded.positions.front();
    ++changed.analysis.front().score.value;
    suite.check(revision != rook::corpus_content_revision(
                                changed, decoded.source, decoded.licence,
                                decoded.generator),
                "content revision changes when frozen teaching evidence changes");

    std::string hostile = encoded.str();
    const auto marker = hostile.find("rookdb\t1");
    hostile.replace(marker, std::string("rookdb\t1").size(), "rookdb\t9");
    suite.rejects(
        [&] {
            std::istringstream bad(hostile);
            static_cast<void>(rook::CorpusDatabase::read(bad));
        },
        "unsupported database version is rejected");

    rook::CorpusMiningOptions invalid = options;
    invalid.stride = 0;
    suite.rejects(
        [&] { rook::PgnCorpusMiner rejected(invalid); },
        "zero mining stride is rejected");
    invalid = options;
    invalid.minimum_ply = invalid.maximum_ply;
    suite.rejects(
        [&] { rook::PgnCorpusMiner rejected(invalid); },
        "an empty sampling interval is rejected");

    suite.rejects(
        [&] {
            rook::CorpusDatabase empty;
            empty.source = options.source;
            empty.licence = options.licence;
            std::ostringstream output;
            empty.write(output);
        },
        "an empty database cannot be serialised as a valid artifact");

    std::string duplicate_metadata = encoded.str();
    const auto insertion = duplicate_metadata.find("meta\tlicence");
    duplicate_metadata.insert(insertion,
                              "meta\tsource\thttps%3A%2F%2Fduplicate.test\n");
    suite.rejects(
        [&] {
            std::istringstream bad(duplicate_metadata);
            static_cast<void>(rook::CorpusDatabase::read(bad));
        },
        "duplicate provenance metadata is rejected");

    suite.rejects(
        [&] {
            std::string oversized(1U * 1'024U * 1'024U + 1U, 'x');
            std::istringstream bad(oversized);
            static_cast<void>(rook::CorpusDatabase::read(bad));
        },
        "database lines are bounded before unrestricted allocation");

    std::string encoded_c1 = encoded.str();
    const auto player = encoded_c1.find("Alpha");
    encoded_c1.replace(player, std::string("Alpha").size(),
                       "Alpha%C2%9B");
    suite.rejects(
        [&] {
            std::istringstream bad(encoded_c1);
            static_cast<void>(rook::CorpusDatabase::read(bad));
        },
        "UTF-8 encoded C1 controls are rejected from corpus text");
    return suite.finish();
}

}  // namespace

int main() {
    try {
        return run();
    } catch (const std::exception& error) {
        std::cerr << "corpus test failed: " << error.what() << '\n';
        return 1;
    }
}
