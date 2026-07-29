#include "rook/analyser.hpp"

#include "rook/position.hpp"
#include "rook/text.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <locale>
#include <map>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <utility>

extern char** environ;

namespace rook {

namespace {

using Clock = std::chrono::steady_clock;

constexpr std::size_t max_command_bytes = 16U * 1024U;
constexpr std::size_t max_engine_line_bytes = 1024U * 1024U;
constexpr std::size_t max_principal_variation_moves = 256U;
constexpr auto maximum_timeout = std::chrono::hours(24);

class AnalysisCancelled final : public std::runtime_error {
  public:
    AnalysisCancelled() : std::runtime_error("analysis cancelled") {}
};

[[noreturn]] void throw_system_error(const std::string_view action,
                                     const int error) {
    throw std::runtime_error(std::string(action) + ": " +
                             std::strerror(error));
}

class FileDescriptor final {
  public:
    FileDescriptor() = default;
    explicit FileDescriptor(const int descriptor) : descriptor_(descriptor) {}

    ~FileDescriptor() {
        if (descriptor_ >= 0) {
            static_cast<void>(::close(descriptor_));
        }
    }

    FileDescriptor(const FileDescriptor&) = delete;
    FileDescriptor& operator=(const FileDescriptor&) = delete;

    FileDescriptor(FileDescriptor&& other) noexcept
        : descriptor_(std::exchange(other.descriptor_, -1)) {}

    FileDescriptor& operator=(FileDescriptor&& other) noexcept {
        if (this != &other) {
            if (descriptor_ >= 0) {
                static_cast<void>(::close(descriptor_));
            }
            descriptor_ = std::exchange(other.descriptor_, -1);
        }
        return *this;
    }

    [[nodiscard]] int get() const noexcept { return descriptor_; }

    [[nodiscard]] int release() noexcept {
        return std::exchange(descriptor_, -1);
    }

  private:
    int descriptor_ = -1;
};

FileDescriptor move_above_standard_descriptors(FileDescriptor descriptor) {
    if (descriptor.get() > STDERR_FILENO) {
        return descriptor;
    }
    const int duplicate =
        ::fcntl(descriptor.get(), F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
    if (duplicate < 0) {
        throw_system_error("cannot relocate UCI descriptor", errno);
    }
    return FileDescriptor{duplicate};
}

void set_close_on_exec(const int descriptor) {
    const int flags = ::fcntl(descriptor, F_GETFD);
    if (flags < 0 || ::fcntl(descriptor, F_SETFD, flags | FD_CLOEXEC) < 0) {
        throw_system_error("cannot protect UCI descriptor", errno);
    }
}

void set_nonblocking(const int descriptor) {
    const int flags = ::fcntl(descriptor, F_GETFL);
    if (flags < 0 || ::fcntl(descriptor, F_SETFL, flags | O_NONBLOCK) < 0) {
        throw_system_error("cannot configure UCI descriptor", errno);
    }
}

class SpawnFileActions final {
  public:
    SpawnFileActions() {
        const int error = ::posix_spawn_file_actions_init(&actions_);
        if (error != 0) {
            throw_system_error("cannot initialise UCI file actions", error);
        }
        initialised_ = true;
    }

    ~SpawnFileActions() {
        if (initialised_) {
            static_cast<void>(::posix_spawn_file_actions_destroy(&actions_));
        }
    }

    SpawnFileActions(const SpawnFileActions&) = delete;
    SpawnFileActions& operator=(const SpawnFileActions&) = delete;

    void duplicate(const int source, const int destination) {
        const int error =
            ::posix_spawn_file_actions_adddup2(&actions_, source, destination);
        if (error != 0) {
            throw_system_error("cannot configure UCI descriptor duplication", error);
        }
    }

    void close(const int descriptor) {
        const int error =
            ::posix_spawn_file_actions_addclose(&actions_, descriptor);
        if (error != 0) {
            throw_system_error("cannot configure UCI descriptor closure", error);
        }
    }

    void open_file(const int descriptor,
                   const char* path,
                   const int flags,
                   const mode_t mode) {
        const int error = ::posix_spawn_file_actions_addopen(
            &actions_, descriptor, path, flags, mode);
        if (error != 0) {
            throw_system_error("cannot configure UCI descriptor opening", error);
        }
    }

    [[nodiscard]] const posix_spawn_file_actions_t* get() const noexcept {
        return &actions_;
    }

  private:
    posix_spawn_file_actions_t actions_{};
    bool initialised_ = false;
};

class SpawnAttributes final {
  public:
    SpawnAttributes() {
        int error = ::posix_spawnattr_init(&attributes_);
        if (error != 0) {
            throw_system_error("cannot initialise UCI spawn attributes", error);
        }
        initialised_ = true;

        error = ::posix_spawnattr_setpgroup(&attributes_, 0);
        if (error != 0) {
            static_cast<void>(::posix_spawnattr_destroy(&attributes_));
            initialised_ = false;
            throw_system_error("cannot configure UCI process group", error);
        }

        short flags = POSIX_SPAWN_SETPGROUP;
#ifdef POSIX_SPAWN_CLOEXEC_DEFAULT
        flags = static_cast<short>(flags | POSIX_SPAWN_CLOEXEC_DEFAULT);
#endif
        error = ::posix_spawnattr_setflags(&attributes_, flags);
        if (error != 0) {
            static_cast<void>(::posix_spawnattr_destroy(&attributes_));
            initialised_ = false;
            throw_system_error("cannot configure UCI spawn flags", error);
        }
    }

    ~SpawnAttributes() {
        if (initialised_) {
            static_cast<void>(::posix_spawnattr_destroy(&attributes_));
        }
    }

    SpawnAttributes(const SpawnAttributes&) = delete;
    SpawnAttributes& operator=(const SpawnAttributes&) = delete;

    [[nodiscard]] const posix_spawnattr_t* get() const noexcept {
        return &attributes_;
    }

  private:
    posix_spawnattr_t attributes_{};
    bool initialised_ = false;
};

class EngineProcess final {
  public:
    explicit EngineProcess(const std::string& path) {
        std::array<int, 2> sockets{};
        if (::socketpair(AF_UNIX, SOCK_STREAM, 0, sockets.data()) != 0) {
            throw_system_error("cannot create UCI channel", errno);
        }
        FileDescriptor parent_socket = move_above_standard_descriptors(
            FileDescriptor{sockets[0]});
        FileDescriptor child_socket = move_above_standard_descriptors(
            FileDescriptor{sockets[1]});

        set_close_on_exec(parent_socket.get());
        set_close_on_exec(child_socket.get());
        set_nonblocking(parent_socket.get());

#ifdef SO_NOSIGPIPE
        int enabled = 1;
        if (::setsockopt(parent_socket.get(), SOL_SOCKET, SO_NOSIGPIPE,
                         &enabled, sizeof(enabled)) != 0) {
            throw_system_error("cannot protect the UCI channel", errno);
        }
#endif

        SpawnFileActions actions;
        actions.duplicate(child_socket.get(), STDIN_FILENO);
        actions.duplicate(child_socket.get(), STDOUT_FILENO);
        actions.open_file(STDERR_FILENO, "/dev/null", O_WRONLY, 0);
        actions.close(parent_socket.get());
        actions.close(child_socket.get());

        SpawnAttributes attributes;
        std::string executable = path;
        std::array<char*, 2> arguments{executable.data(), nullptr};
        pid_t spawned = -1;
        const int error = ::posix_spawnp(&spawned, executable.c_str(),
                                         actions.get(), attributes.get(),
                                         arguments.data(), environ);
        if (error != 0) {
            throw_system_error("cannot start UCI engine", error);
        }

        pid_ = spawned;
        process_group_ = spawned;
        socket_ = parent_socket.release();
    }

    ~EngineProcess() { finish(); }

    EngineProcess(const EngineProcess&) = delete;
    EngineProcess& operator=(const EngineProcess&) = delete;

    void send_line(const std::string_view line,
                   const Clock::time_point deadline,
                   const std::stop_token stop_token) {
        if (line.size() >= max_command_bytes ||
            line.find_first_of("\r\n") != std::string_view::npos) {
            throw std::invalid_argument("invalid UCI command");
        }
        std::string wire{line};
        wire.push_back('\n');

        std::size_t sent = 0;
        while (sent < wire.size()) {
            check_deadline(deadline, stop_token);
#ifdef MSG_NOSIGNAL
            constexpr int send_flags = MSG_NOSIGNAL;
#else
            constexpr int send_flags = 0;
#endif
            const auto count = ::send(socket_, wire.data() + sent,
                                      wire.size() - sent, send_flags);
            if (count > 0) {
                sent += static_cast<std::size_t>(count);
                continue;
            }
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                wait_for_io(POLLOUT, deadline, stop_token);
                continue;
            }
            throw std::runtime_error("UCI engine closed its input");
        }
    }

    [[nodiscard]] std::string read_line(
        const Clock::time_point deadline,
        const std::stop_token stop_token) {
        while (true) {
            const auto newline = buffered_.find('\n');
            if (newline != std::string::npos) {
                if (newline > max_engine_line_bytes) {
                    throw std::runtime_error(
                        "UCI engine produced an overlong line");
                }
                auto line = buffered_.substr(0, newline);
                buffered_.erase(0, newline + 1);
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                const bool has_control = has_unsafe_utf8(line) ||
                    std::any_of(line.begin(), line.end(), [](const char ch) {
                        const auto byte = static_cast<unsigned char>(ch);
                        return byte < 0x20U || byte == 0x7fU;
                    });
                if (has_control) {
                    throw std::runtime_error(
                        "UCI engine produced a control byte");
                }
                return line;
            }
            if (buffered_.size() > max_engine_line_bytes) {
                throw std::runtime_error("UCI engine produced an overlong line");
            }

            wait_for_io(POLLIN, deadline, stop_token);
            std::array<char, 4096> block{};
            const auto count = ::recv(socket_, block.data(), block.size(), 0);
            if (count > 0) {
                buffered_.append(block.data(), static_cast<std::size_t>(count));
                continue;
            }
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                continue;
            }
            throw std::runtime_error("UCI engine stopped unexpectedly");
        }
    }

  private:
    static void check_deadline(const Clock::time_point deadline,
                               const std::stop_token stop_token) {
        if (stop_token.stop_requested()) {
            throw AnalysisCancelled{};
        }
        if (Clock::now() >= deadline) {
            throw std::runtime_error("UCI engine timed out");
        }
    }

    void wait_for_io(const short events,
                     const Clock::time_point deadline,
                     const std::stop_token stop_token) const {
        while (true) {
            check_deadline(deadline, stop_token);
            const auto remaining =
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    deadline - Clock::now());
            const auto wait = std::clamp<long long>(remaining.count(), 1, 50);
            pollfd descriptor{socket_, events, 0};
            const int ready = ::poll(&descriptor, 1, static_cast<int>(wait));
            if (ready < 0 && errno == EINTR) {
                continue;
            }
            if (ready < 0) {
                throw_system_error("cannot poll UCI engine", errno);
            }
            if (ready == 0) {
                continue;
            }
            if ((descriptor.revents & events) != 0) {
                return;
            }
            if ((descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
                throw std::runtime_error("UCI engine stopped unexpectedly");
            }
        }
    }

    [[nodiscard]] bool reap_nonblocking() noexcept {
        if (pid_ <= 0) {
            return true;
        }
        int status = 0;
        while (true) {
            const pid_t result = ::waitpid(pid_, &status, WNOHANG);
            if (result == pid_) {
                pid_ = -1;
                return true;
            }
            if (result == 0) {
                return false;
            }
            if (result < 0 && errno == EINTR) {
                continue;
            }
            if (result < 0 && errno == ECHILD) {
                pid_ = -1;
                return true;
            }
            return false;
        }
    }

    [[nodiscard]] bool wait_for_exit(const int attempts) noexcept {
        for (int attempt = 0; attempt < attempts; ++attempt) {
            if (reap_nonblocking()) {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return reap_nonblocking();
    }

    void reap_blocking() noexcept {
        if (pid_ <= 0) {
            return;
        }
        int status = 0;
        while (true) {
            const pid_t result = ::waitpid(pid_, &status, 0);
            if (result == pid_ || (result < 0 && errno == ECHILD)) {
                pid_ = -1;
                return;
            }
            if (result < 0 && errno == EINTR) {
                continue;
            }
            return;
        }
    }

    void signal_group(const int signal) const noexcept {
        if (process_group_ > 0) {
            static_cast<void>(::kill(-process_group_, signal));
        }
    }

    void finish() noexcept {
        if (process_group_ <= 0) {
            return;
        }
        if (socket_ >= 0) {
            constexpr std::string_view quit = "quit\n";
#ifdef MSG_NOSIGNAL
            constexpr int send_flags = MSG_DONTWAIT | MSG_NOSIGNAL;
#else
            constexpr int send_flags = MSG_DONTWAIT;
#endif
            static_cast<void>(
                ::send(socket_, quit.data(), quit.size(), send_flags));
            static_cast<void>(::close(socket_));
            socket_ = -1;
        }

        static_cast<void>(wait_for_exit(10));
        signal_group(SIGTERM);
        static_cast<void>(wait_for_exit(10));
        signal_group(SIGKILL);
        reap_blocking();
        process_group_ = -1;
    }

    pid_t pid_ = -1;
    pid_t process_group_ = -1;
    int socket_ = -1;
    std::string buffered_;
};

std::vector<std::string> words(const std::string& line) {
    std::istringstream input(line);
    input.imbue(std::locale::classic());
    std::vector<std::string> result;
    for (std::string word; input >> word;) {
        result.push_back(std::move(word));
    }
    return result;
}

std::optional<int> integer(const std::string_view text) {
    int value = 0;
    const auto parsed =
        std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

std::optional<AnalysisLine> parse_info(const std::string& line,
                                       const int max_rank,
                                       const int max_depth) {
    const auto tokens = words(line);
    if (tokens.empty() || tokens[0] != "info") {
        return std::nullopt;
    }

    AnalysisLine result;
    bool saw_depth = false;
    bool saw_score = false;
    for (std::size_t index = 1; index < tokens.size(); ++index) {
        if (tokens[index] == "lowerbound" || tokens[index] == "upperbound") {
            return std::nullopt;
        }
        if (tokens[index] == "depth" && index + 1 < tokens.size()) {
            if (const auto value = integer(tokens[++index]); value.has_value()) {
                result.depth = *value;
                saw_depth = true;
            }
        } else if (tokens[index] == "multipv" && index + 1 < tokens.size()) {
            if (const auto value = integer(tokens[++index]); value.has_value()) {
                result.rank = *value;
            }
        } else if (tokens[index] == "score" && index + 2 < tokens.size()) {
            const auto kind = tokens[++index];
            const auto value = integer(tokens[++index]);
            if (value.has_value() && kind == "cp") {
                result.score = {ScoreKind::centipawns, *value};
                saw_score = true;
            } else if (value.has_value() && kind == "mate") {
                result.score = {ScoreKind::mate, *value};
                saw_score = true;
            }
        } else if (tokens[index] == "pv") {
            const auto first =
                tokens.begin() + static_cast<std::ptrdiff_t>(index + 1);
            const auto count = static_cast<std::size_t>(tokens.end() - first);
            if (count > max_principal_variation_moves) {
                return std::nullopt;
            }
            result.moves.assign(first, tokens.end());
            break;
        }
    }
    if (!saw_depth || result.rank < 1 || result.rank > max_rank ||
        result.depth < 1 || result.depth > max_depth || !saw_score ||
        result.moves.empty()) {
        return std::nullopt;
    }
    return result;
}

bool legal_principal_variation(const Position& root,
                               const std::vector<std::string>& moves) {
    try {
        Position position = root;
        for (const auto& move : moves) {
            position = position.play_uci(move);
        }
        return true;
    } catch (const std::invalid_argument&) {
        return false;
    }
}

std::string wait_for(EngineProcess& process,
                     const std::string_view expected,
                     const Clock::time_point deadline,
                     const std::stop_token stop_token,
                     std::string* engine_name = nullptr) {
    while (true) {
        const auto line = process.read_line(deadline, stop_token);
        if (engine_name != nullptr && line.starts_with("id name ")) {
            constexpr std::size_t maximum_engine_name_size = 256;
            const auto name = line.substr(std::string("id name ").size());
            if (name.size() > maximum_engine_name_size) {
                throw std::runtime_error("UCI engine name exceeds 256 bytes");
            }
            *engine_name = name;
        }
        if (line == expected || line.starts_with(std::string(expected) + " ")) {
            return line;
        }
    }
}

bool executable_file(const std::string& path) noexcept {
    struct stat information {};
    return ::stat(path.c_str(), &information) == 0 &&
           S_ISREG(information.st_mode) && ::access(path.c_str(), X_OK) == 0;
}

bool executable_on_path(const std::string& name) noexcept {
    try {
        if (name.empty()) {
            return false;
        }
        if (name.find('/') != std::string::npos) {
            return executable_file(name);
        }
        const char* path_value = std::getenv("PATH");
        if (path_value == nullptr) {
            return false;
        }
        const std::string_view path{path_value};
        std::size_t start = 0;
        while (start <= path.size()) {
            const auto separator = path.find(':', start);
            const auto directory = path.substr(
                start, separator == std::string_view::npos
                           ? std::string_view::npos
                           : separator - start);
            std::string candidate = directory.empty() ? "." : std::string(directory);
            candidate.push_back('/');
            candidate += name;
            if (executable_file(candidate)) {
                return true;
            }
            if (separator == std::string_view::npos) {
                break;
            }
            start = separator + 1;
        }
        return false;
    } catch (...) {
        return false;
    }
}

}  // namespace

struct AnalysisWorker::State {
    mutable std::mutex mutex;
    std::condition_variable_any changed;
    std::optional<AnalysisRequest> pending;
    std::optional<AnalysisResult> result;
    std::shared_ptr<std::stop_source> active_stop;
    std::uint64_t next_id = 1;
    std::uint64_t latest_id = 0;
    std::uint64_t active_id = 0;
};

std::string AnalysisScore::text() const {
    switch (kind) {
        case ScoreKind::unknown:
            return "?";
        case ScoreKind::centipawns: {
            std::ostringstream output;
            output.imbue(std::locale::classic());
            output.setf(std::ios::fixed);
            output.precision(2);
            output << static_cast<double>(value) / 100.0;
            return output.str();
        }
        case ScoreKind::mate:
            return "M" + std::to_string(value);
    }
    return "?";
}

bool NullAnalyser::available() const noexcept { return false; }

std::string NullAnalyser::identity() const { return "none"; }

AnalysisResult NullAnalyser::analyse(const AnalysisRequest& request,
                                     const std::stop_token stop_token) {
    AnalysisResult result;
    result.request = request;
    result.engine = identity();
    result.cancelled = stop_token.stop_requested();
    if (!result.cancelled) {
        result.error = "no UCI analyser is configured";
    }
    return result;
}

UciAnalyser::UciAnalyser(std::string engine_path,
                         const std::chrono::milliseconds timeout)
    : engine_path_(std::move(engine_path)), timeout_(timeout) {
    if (engine_path_.empty()) {
        throw std::invalid_argument("UCI engine path cannot be empty");
    }
    if (has_unsafe_utf8(engine_path_) ||
        std::any_of(engine_path_.begin(), engine_path_.end(), [](const char ch) {
            const auto byte = static_cast<unsigned char>(ch);
            return byte < 0x20U || byte == 0x7fU;
        })) {
        throw std::invalid_argument("UCI engine path contains a control byte");
    }
    if (timeout_ <= std::chrono::milliseconds::zero() ||
        timeout_ > maximum_timeout) {
        throw std::invalid_argument("UCI timeout is outside the supported range");
    }
}

bool UciAnalyser::available() const noexcept {
    return executable_on_path(engine_path_);
}

std::string UciAnalyser::identity() const { return "uci:" + engine_path_; }

AnalysisResult UciAnalyser::analyse(const AnalysisRequest& request,
                                    const std::stop_token stop_token) {
    if (request.depth < 1 || request.depth > 128 || request.multi_pv < 1 ||
        request.multi_pv > 32) {
        throw std::invalid_argument("invalid UCI analysis request");
    }
    const Position position = Position::from_fen(request.fen);
    const std::string canonical_fen = position.fen();
    if (request.search_moves.size() > 32U) {
        throw std::invalid_argument("too many UCI root search moves");
    }
    std::vector<std::string> search_moves;
    search_moves.reserve(request.search_moves.size());
    for (const auto& move : request.search_moves) {
        const auto canonical = position.parse_uci(move).uci();
        if (std::find(search_moves.begin(), search_moves.end(), canonical) !=
            search_moves.end()) {
            throw std::invalid_argument("duplicate UCI root search move");
        }
        search_moves.push_back(canonical);
    }
    if (!search_moves.empty() &&
        static_cast<std::size_t>(request.multi_pv) != search_moves.size()) {
        throw std::invalid_argument(
            "restricted UCI search must score every requested root move");
    }
    if (!available()) {
        throw std::runtime_error("UCI engine is not executable: " + engine_path_);
    }

    AnalysisResult result;
    result.request = request;
    result.request.search_moves = search_moves;
    result.engine = identity();
    if (stop_token.stop_requested()) {
        result.cancelled = true;
        return result;
    }

    try {
        EngineProcess process{engine_path_};
        const auto deadline = Clock::now() + timeout_;
        std::string engine_name;

        process.send_line("uci", deadline, stop_token);
        static_cast<void>(
            wait_for(process, "uciok", deadline, stop_token, &engine_name));
        process.send_line("setoption name MultiPV value " +
                              std::to_string(request.multi_pv),
                          deadline, stop_token);
        process.send_line("isready", deadline, stop_token);
        static_cast<void>(wait_for(process, "readyok", deadline, stop_token));
        process.send_line("position fen " + canonical_fen, deadline, stop_token);
        std::string go = "go depth " + std::to_string(request.depth);
        if (!search_moves.empty()) {
            go += " searchmoves";
            for (const auto& move : search_moves) {
                go += " " + move;
            }
        }
        process.send_line(go, deadline, stop_token);

        result.engine = engine_name.empty() ? identity() : engine_name;
        std::map<int, AnalysisLine> lines;
        while (true) {
            const auto line = process.read_line(deadline, stop_token);
            if (line.starts_with("bestmove ")) {
                const auto tokens = words(line);
                if (tokens.size() >= 2) {
                    result.best_move = tokens[1];
                }
                break;
            }
            auto parsed = parse_info(line, request.multi_pv, request.depth);
            if (!parsed.has_value() ||
                (!search_moves.empty() &&
                 std::find(search_moves.begin(), search_moves.end(),
                           parsed->moves.front()) == search_moves.end()) ||
                !legal_principal_variation(position, parsed->moves)) {
                continue;
            }
            const auto existing = lines.find(parsed->rank);
            if (existing == lines.end() || parsed->depth >= existing->second.depth) {
                lines[parsed->rank] = std::move(*parsed);
            }
        }

        if (result.best_move.empty()) {
            throw std::runtime_error("UCI engine did not return a best move");
        }
        const bool no_legal_moves = position.legal_moves().empty();
        if (result.best_move == "(none)" || result.best_move == "0000") {
            if (!no_legal_moves) {
                throw std::runtime_error(
                    "UCI engine returned no move for a playable position");
            }
        } else {
            try {
                static_cast<void>(position.parse_uci(result.best_move));
            } catch (const std::invalid_argument&) {
                throw std::runtime_error("UCI engine returned an illegal best move");
            }
            if (!search_moves.empty() &&
                std::find(search_moves.begin(), search_moves.end(),
                          result.best_move) == search_moves.end()) {
                throw std::runtime_error(
                    "UCI engine ignored the requested root moves");
            }
        }

        if (!no_legal_moves && lines.empty()) {
            throw std::runtime_error(
                "UCI engine returned no exact scored principal variation");
        }
        if (!no_legal_moves) {
            const auto first = lines.find(1);
            if (first == lines.end() || first->second.moves.empty() ||
                first->second.moves.front() != result.best_move) {
                throw std::runtime_error(
                    "UCI best move contradicts its first principal variation");
            }
        }

        if (!search_moves.empty()) {
            for (const auto& move : search_moves) {
                const bool scored = std::any_of(
                    lines.begin(), lines.end(), [&move](const auto& entry) {
                        return !entry.second.moves.empty() &&
                               entry.second.moves.front() == move;
                    });
                if (!scored) {
                    throw std::runtime_error(
                        "UCI engine did not score every requested root move");
                }
            }
        }

        for (auto& [rank, analysis_line] : lines) {
            static_cast<void>(rank);
            result.lines.push_back(std::move(analysis_line));
        }
        return result;
    } catch (const AnalysisCancelled&) {
        result.lines.clear();
        result.best_move.clear();
        result.cancelled = true;
        return result;
    }
}

AnalysisWorker::AnalysisWorker(std::unique_ptr<Analyser> analyser)
    : analyser_(std::move(analyser)), state_(std::make_unique<State>()) {
    if (!analyser_) {
        throw std::invalid_argument("analysis worker needs an analyser");
    }
    available_ = analyser_->available();
    identity_ = analyser_->identity();
    worker_ = std::jthread([this](const std::stop_token token) { run(token); });
}

AnalysisWorker::~AnalysisWorker() {
    cancel();
    worker_.request_stop();
    state_->changed.notify_all();
}

bool AnalysisWorker::available() const noexcept { return available_; }

const std::string& AnalysisWorker::identity() const noexcept { return identity_; }

std::uint64_t AnalysisWorker::submit(std::string fen,
                                     const int depth,
                                     const int multi_pv,
                                     std::vector<std::string> search_moves) {
    if (fen.empty() || depth < 1 || depth > 128 || multi_pv < 1 ||
        multi_pv > 32 || search_moves.size() > 32U ||
        (!search_moves.empty() &&
         search_moves.size() != static_cast<std::size_t>(multi_pv))) {
        throw std::invalid_argument("invalid analysis work request");
    }

    std::shared_ptr<std::stop_source> previous_stop;
    std::uint64_t request_id = 0;
    {
        std::lock_guard lock{state_->mutex};
        previous_stop = state_->active_stop;
        AnalysisRequest request;
        request.id = state_->next_id++;
        request.position_hash = position_hash(fen);
        request.fen = std::move(fen);
        request.search_moves = std::move(search_moves);
        request.depth = depth;
        request.multi_pv = multi_pv;
        state_->latest_id = request.id;
        request_id = request.id;
        state_->pending = std::move(request);
        state_->result.reset();
    }
    if (previous_stop) {
        previous_stop->request_stop();
    }
    state_->changed.notify_all();
    return request_id;
}

std::optional<AnalysisResult> AnalysisWorker::poll(
    const std::uint64_t request_id) const {
    std::lock_guard lock{state_->mutex};
    if (!state_->result.has_value() ||
        state_->result->request.id != request_id ||
        state_->result->request.position_hash !=
            position_hash(state_->result->request.fen)) {
        return std::nullopt;
    }
    return state_->result;
}

bool AnalysisWorker::busy(const std::uint64_t request_id) const {
    std::lock_guard lock{state_->mutex};
    return (state_->pending.has_value() && state_->pending->id == request_id) ||
           state_->active_id == request_id;
}

void AnalysisWorker::cancel() {
    std::shared_ptr<std::stop_source> active_stop;
    {
        std::lock_guard lock{state_->mutex};
        active_stop = state_->active_stop;
        state_->pending.reset();
        state_->result.reset();
        state_->latest_id = 0;
    }
    if (active_stop) {
        active_stop->request_stop();
    }
    state_->changed.notify_all();
}

void AnalysisWorker::run(const std::stop_token stop_token) {
    while (!stop_token.stop_requested()) {
        AnalysisRequest request;
        std::shared_ptr<std::stop_source> request_stop;
        {
            std::unique_lock lock{state_->mutex};
            state_->changed.wait(lock, stop_token, [this] {
                return state_->pending.has_value();
            });
            if (stop_token.stop_requested()) {
                return;
            }
            request = std::move(*state_->pending);
            state_->pending.reset();
            request_stop = std::make_shared<std::stop_source>();
            state_->active_stop = request_stop;
            state_->active_id = request.id;
        }

        AnalysisResult result;
        result.request = request;
        result.engine = identity_;
        try {
            result = analyser_->analyse(request, request_stop->get_token());
            result.request = request;
            if (result.engine.empty()) {
                result.engine = identity_;
            }
        } catch (const AnalysisCancelled&) {
            result.cancelled = true;
        } catch (const std::exception& error) {
            result.error = error.what();
        }

        {
            std::lock_guard lock{state_->mutex};
            state_->active_id = 0;
            state_->active_stop.reset();
            if (request.id == state_->latest_id &&
                request.position_hash == position_hash(request.fen)) {
                state_->result = std::move(result);
            }
        }
    }
}

std::uint64_t position_hash(const std::string_view fen) noexcept {
    constexpr std::uint64_t offset = 14695981039346656037ULL;
    constexpr std::uint64_t prime = 1099511628211ULL;
    std::uint64_t result = offset;
    for (const char ch : fen) {
        const auto byte = static_cast<unsigned char>(ch);
        result ^= byte;
        result *= prime;
    }
    return result;
}

}  // namespace rook
