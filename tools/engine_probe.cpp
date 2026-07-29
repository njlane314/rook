#include "rook/analyser.hpp"
#include "rook/position.hpp"

#include <charconv>
#include <chrono>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <system_error>

namespace {

int parse_depth(const std::string_view text) {
    int depth = 0;
    const auto parsed =
        std::from_chars(text.data(), text.data() + text.size(), depth);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() ||
        depth < 1 || depth > 128) {
        throw std::invalid_argument("depth must be an integer from 1 to 128");
    }
    return depth;
}

}  // namespace

int main(const int argc, char** argv) {
    if (argc != 4) {
        std::cerr << "usage: rook-engine-probe ENGINE FEN DEPTH\n";
        return 64;
    }
    try {
        const auto position = rook::Position::from_fen(argv[2]);
        const int depth = parse_depth(argv[3]);
        rook::UciAnalyser analyser{argv[1], std::chrono::seconds(30)};
        if (!analyser.available()) {
            std::cerr << "rook-engine-probe: analyser is not executable: "
                      << analyser.identity() << '\n';
            return 69;
        }

        rook::AnalysisRequest request;
        request.id = 1;
        request.fen = position.fen();
        request.position_hash = rook::position_hash(request.fen);
        request.depth = depth;
        request.multi_pv = 3;
        const auto result = analyser.analyse(request, std::stop_token{});

        std::cout << "ANALYSER  " << result.engine << '\n'
                  << "FEN       " << request.fen << '\n'
                  << "HASH      " << request.position_hash << '\n'
                  << "DEPTH     " << request.depth << '\n';
        for (const auto& line : result.lines) {
            std::cout << "PV " << line.rank << "      " << line.score.text();
            for (const auto& move : line.moves) {
                std::cout << ' ' << move;
            }
            std::cout << '\n';
        }
        std::cout << "BEST      " << result.best_move << '\n';
        return 0;
    } catch (const std::invalid_argument& error) {
        std::cerr << "rook-engine-probe: " << error.what() << '\n';
        return 65;
    } catch (const std::exception& error) {
        std::cerr << "rook-engine-probe: " << error.what() << '\n';
        return 1;
    }
}
