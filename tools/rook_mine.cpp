#include "rook/corpus.hpp"
#include "rook/native_engine.hpp"
#include "rook/text.hpp"

#include <atomic>
#include <charconv>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

#include <unistd.h>
#include <sys/stat.h>

namespace {

struct Options final {
    rook::CorpusMiningOptions mining;
    std::filesystem::path input;
    std::filesystem::path output = "-";
    int depth = 3;
    int multi_pv = 3;
    std::uint64_t nodes = 50'000;
};

bool has_control_byte(const std::string_view value) noexcept {
    if (rook::has_unsafe_utf8(value)) {
        return true;
    }
    for (const char raw : value) {
        const auto byte = static_cast<unsigned char>(raw);
        if (byte < 0x20U || byte == 0x7fU) {
            return true;
        }
    }
    return false;
}

void usage(std::ostream& output) {
    output
        << "usage: rook-mine [options] PGN|-\n\n"
        << "Stream grandmaster PGN games into a bounded ROOK exercise database.\n"
        << "Compressed archives are supplied through stdin, for example:\n"
        << "  zstd -dc lichess.pgn.zst | rook-mine --output games.rookdb -\n\n"
        << "options:\n"
        << "  --output FILE         database output, or '-' (default: -)\n"
        << "  --source URL          corpus attribution URL\n"
        << "  --licence URL         corpus licence URL\n"
        << "  --players gm          GM-v-GM or both players at minimum rating\n"
        << "  --min-rating N        fallback rating threshold (default: 2500)\n"
        << "  --min-ply N           first sampled ply (default: 12)\n"
        << "  --max-ply N           exclusive final sampled ply (default: 100)\n"
        << "  --stride N            sample every Nth ply (default: 4)\n"
        << "  --max-games N         stop after N games; 0 is unlimited\n"
        << "  --max-positions N     retain at most N positions (default: 4096)\n"
        << "  --depth N             native search depth (default: 3)\n"
        << "  --multi-pv N          retained engine roots (default: 3)\n"
        << "  --nodes N             nodes per position (default: 50000)\n"
        << "  --help                show this help\n";
}

template <typename Integer>
Integer parse_integer(const std::string_view text,
                      const std::string_view option,
                      const Integer minimum,
                      const Integer maximum) {
    Integer value{};
    const auto result =
        std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size() ||
        value < minimum || value > maximum) {
        throw std::runtime_error(std::string(option) + " is out of range");
    }
    return value;
}

Options parse_options(const int argc, char** argv) {
    Options options;
    options.mining.source = "https://database.lichess.org/#broadcasts";
    bool end_options = false;
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (has_control_byte(argument)) {
            throw std::runtime_error("argument contains a control byte");
        }
        if (!end_options && argument == "--") {
            end_options = true;
            continue;
        }
        if (!end_options && argument == "--help") {
            usage(std::cout);
            std::exit(0);
        }
        if (!end_options && argument.starts_with("--")) {
            if (index + 1 >= argc) {
                throw std::runtime_error(argument + " requires a value");
            }
            const std::string value = argv[++index];
            if (value.empty() || has_control_byte(value)) {
                throw std::runtime_error(
                    "option value is empty or contains a control byte");
            }
            if (argument == "--output") {
                options.output = value;
            } else if (argument == "--source") {
                options.mining.source = value;
            } else if (argument == "--licence") {
                options.mining.licence = value;
            } else if (argument == "--players") {
                if (value != "gm") {
                    throw std::runtime_error("--players currently supports only gm");
                }
            } else if (argument == "--min-rating") {
                options.mining.minimum_rating =
                    parse_integer<int>(value, argument, 0, 4'000);
            } else if (argument == "--min-ply") {
                options.mining.minimum_ply = parse_integer<std::size_t>(
                    value, argument, 0, 1'000);
            } else if (argument == "--max-ply") {
                options.mining.maximum_ply = parse_integer<std::size_t>(
                    value, argument, 1, 1'000);
            } else if (argument == "--stride") {
                options.mining.stride = parse_integer<std::size_t>(
                    value, argument, 1, 1'000);
            } else if (argument == "--max-games") {
                options.mining.maximum_games = parse_integer<std::size_t>(
                    value, argument, 0, 100'000'000);
            } else if (argument == "--max-positions") {
                options.mining.maximum_positions = parse_integer<std::size_t>(
                    value, argument, 1, 100'000);
            } else if (argument == "--depth") {
                options.depth = parse_integer<int>(value, argument, 1, 32);
            } else if (argument == "--multi-pv") {
                options.multi_pv = parse_integer<int>(value, argument, 1, 32);
            } else if (argument == "--nodes") {
                options.nodes = parse_integer<std::uint64_t>(
                    value, argument, 1, 100'000'000);
            } else {
                throw std::runtime_error("unknown option " + argument);
            }
            continue;
        }
        if (!options.input.empty()) {
            throw std::runtime_error("exactly one PGN input is required");
        }
        options.input = argument;
    }
    if (options.input.empty()) {
        throw std::runtime_error("a PGN file or '-' is required");
    }
    if (options.input.extension() == ".zst") {
        throw std::runtime_error(
            "compressed PGN is not linked into ROOK; use 'zstd -dc FILE | "
            "rook-mine -'");
    }
    return options;
}

[[nodiscard]] int close_on_exec_flag() noexcept {
#ifdef O_CLOEXEC
    return O_CLOEXEC;
#else
    return 0;
#endif
}

[[nodiscard]] int no_follow_flag() noexcept {
#ifdef O_NOFOLLOW
    return O_NOFOLLOW;
#else
    return 0;
#endif
}

[[nodiscard]] int directory_flag() noexcept {
#ifdef O_DIRECTORY
    return O_DIRECTORY;
#else
    return 0;
#endif
}

void validate_output_entry(const int directory, const std::string& filename) {
    struct stat status {};
    if (::fstatat(directory, filename.c_str(), &status,
                  AT_SYMLINK_NOFOLLOW) == 0) {
        if (S_ISLNK(status.st_mode)) {
            throw std::runtime_error("database output path is a symbolic link");
        }
        if (!S_ISREG(status.st_mode)) {
            throw std::runtime_error("database output path is not a regular file");
        }
        return;
    }
    if (errno != ENOENT) {
        throw std::system_error(errno, std::generic_category(),
                                "inspect database output path");
    }
}

void write_all(const int descriptor, const std::string_view content) {
    std::size_t written = 0;
    while (written < content.size()) {
        const auto count = ::write(descriptor, content.data() + written,
                                   content.size() - written);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw std::system_error(errno, std::generic_category(),
                                    "write database temporary file");
        }
        if (count == 0) {
            throw std::runtime_error("database write made no progress");
        }
        written += static_cast<std::size_t>(count);
    }
}

void sync_descriptor(const int descriptor, const std::string_view subject) {
    while (::fsync(descriptor) != 0) {
        if (errno == EINTR) {
            continue;
        }
        throw std::system_error(errno, std::generic_category(),
                                "sync " + std::string(subject));
    }
}

void atomic_write_database(const std::filesystem::path& path,
                           const std::string_view content) {
    const std::string filename = path.filename().string();
    if (path.empty() || filename.empty() || filename == "." ||
        filename == "..") {
        throw std::invalid_argument("database output needs a filename");
    }
    const auto parent = path.parent_path().empty() ? std::filesystem::path{"."}
                                                   : path.parent_path();
    const int directory = ::open(parent.c_str(),
                                 O_RDONLY | close_on_exec_flag() |
                                     directory_flag());
    if (directory < 0) {
        throw std::system_error(errno, std::generic_category(),
                                "open database output directory");
    }

    int descriptor = -1;
    std::string temporary;
    bool renamed = false;
    try {
        validate_output_entry(directory, filename);
        static std::atomic<std::uint64_t> nonce{0};
        for (int attempt = 0; attempt < 128 && descriptor < 0; ++attempt) {
            temporary = ".rook-db-" +
                        std::to_string(static_cast<long long>(::getpid())) +
                        '-' + std::to_string(nonce.fetch_add(1)) + ".tmp";
            descriptor = ::openat(directory, temporary.c_str(),
                                  O_WRONLY | O_CREAT | O_EXCL |
                                      close_on_exec_flag() | no_follow_flag(),
                                  S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH);
            if (descriptor < 0 && errno != EEXIST) {
                throw std::system_error(errno, std::generic_category(),
                                        "open database temporary file");
            }
        }
        if (descriptor < 0) {
            throw std::runtime_error(
                "cannot create a unique database temporary file");
        }
        write_all(descriptor, content);
        sync_descriptor(descriptor, "database temporary file");
        if (::close(descriptor) != 0) {
            const int error = errno;
            descriptor = -1;
            throw std::system_error(error, std::generic_category(),
                                    "close database temporary file");
        }
        descriptor = -1;
        validate_output_entry(directory, filename);
        if (::renameat(directory, temporary.c_str(), directory,
                       filename.c_str()) != 0) {
            throw std::system_error(errno, std::generic_category(),
                                    "replace database output file");
        }
        renamed = true;
        while (::fsync(directory) != 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EINVAL || errno == ENOTSUP) {
                break;
            }
            throw std::system_error(errno, std::generic_category(),
                                    "sync database output directory");
        }
    } catch (...) {
        if (descriptor >= 0) {
            static_cast<void>(::close(descriptor));
        }
        if (!temporary.empty() && !renamed) {
            static_cast<void>(::unlinkat(directory, temporary.c_str(), 0));
        }
        static_cast<void>(::close(directory));
        throw;
    }
    static_cast<void>(::close(directory));
}

void write_database(const rook::CorpusDatabase& database,
                    const std::filesystem::path& output_path) {
    if (output_path == "-") {
        database.write(std::cout);
        return;
    }
    std::ostringstream output;
    database.write(output);
    atomic_write_database(output_path, output.str());
}

int run(const int argc, char** argv) {
    const Options options = parse_options(argc, argv);
    std::ifstream file;
    std::istream* input = &std::cin;
    if (options.input != "-") {
        file.open(options.input, std::ios::binary);
        if (!file) {
            throw std::runtime_error("cannot open PGN input " +
                                     options.input.string());
        }
        input = &file;
    }

    rook::PgnCorpusMiner miner(options.mining);
    const auto stats = miner.mine(
        *input, [](const std::uint64_t game, const std::string_view message) {
            std::cerr << "rook-mine: game " << game << " rejected: "
                      << message << '\n';
        });
    auto database = miner.database();
    const rook::NativeEngine engine{{options.depth, options.nodes}};
    std::uint64_t analysed = 0;
    for (auto& position : database.positions) {
        rook::AnalysisRequest request;
        request.id = analysed + 1;
        request.position_hash = rook::position_hash(position.fen);
        request.fen = position.fen;
        request.depth = options.depth;
        request.multi_pv = options.multi_pv;
        const auto result = engine.search(request);
        position.search.engine = result.provenance.engine;
        position.search.algorithm = result.provenance.algorithm;
        position.search.requested_depth = result.provenance.requested_depth;
        position.search.completed_depth = result.provenance.completed_depth;
        position.search.multi_pv = options.multi_pv;
        position.search.nodes = result.provenance.nodes;
        position.search.node_limit = result.provenance.limits.maximum_nodes;
        position.search.node_limit_reached =
            result.provenance.node_limit_reached;
        position.analysis = result.analysis.lines;
        ++analysed;
    }
    write_database(database, options.output);
    std::cerr << "rook-mine: " << stats.games_seen << " games, "
              << stats.games_accepted << " accepted, "
              << stats.games_filtered << " filtered, "
              << stats.games_rejected << " rejected; "
              << database.positions.size() << " positions analysed by "
              << engine.identity() << '\n';
    return 0;
}

}  // namespace

int main(const int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "rook-mine: " << error.what() << '\n';
        return 1;
    }
}
