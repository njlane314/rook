#include "rook/scope.hpp"

#include "rook/position.hpp"

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <fcntl.h>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

#include <sys/stat.h>
#include <unistd.h>

namespace {

std::string canonical_move(const std::optional<std::string>& move) {
    if (!move.has_value()) {
        return "-";
    }
    return rook::Move::from_uci(*move).uci();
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
                                    "write scope temporary file");
        }
        if (count == 0) {
            throw std::runtime_error("scope write made no progress");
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

void validate_output_entry(const int directory,
                           const std::string& filename) {
    struct stat status {};
    if (::fstatat(directory, filename.c_str(), &status,
                  AT_SYMLINK_NOFOLLOW) == 0) {
        if (S_ISLNK(status.st_mode)) {
            throw std::runtime_error("scope output path is a symbolic link");
        }
        if (!S_ISREG(status.st_mode)) {
            throw std::runtime_error("scope output path is not a regular file");
        }
        return;
    }
    if (errno != ENOENT) {
        throw std::system_error(errno, std::generic_category(),
                                "inspect scope output path");
    }
}

void atomic_write(const std::filesystem::path& path,
                  const std::string_view content) {
    if (path.empty() || path.native().find('\0') != std::string::npos) {
        throw std::invalid_argument("scope output path is empty or invalid");
    }
    const std::string filename = path.filename().string();
    if (filename.empty() || filename == "." || filename == "..") {
        throw std::invalid_argument("scope output path needs a filename");
    }

    const auto parent = path.parent_path().empty() ? std::filesystem::path{"."}
                                                   : path.parent_path();
    const int directory = ::open(parent.c_str(),
                                 O_RDONLY | close_on_exec_flag() |
                                     directory_flag());
    if (directory < 0) {
        throw std::system_error(errno, std::generic_category(),
                                "open scope output directory");
    }

    int descriptor = -1;
    std::string temporary;
    bool renamed = false;
    try {
        struct stat directory_status {};
        if (::fstat(directory, &directory_status) != 0) {
            throw std::system_error(errno, std::generic_category(),
                                    "inspect scope output directory");
        }
        if (!S_ISDIR(directory_status.st_mode)) {
            throw std::runtime_error("scope output parent is not a directory");
        }
        validate_output_entry(directory, filename);

        static std::atomic<std::uint64_t> nonce{0};
        for (int attempt = 0; attempt < 128 && descriptor < 0; ++attempt) {
            temporary = ".rook-scope-" +
                        std::to_string(static_cast<long long>(::getpid())) +
                        '-' + std::to_string(nonce.fetch_add(1)) + ".tmp";
            descriptor = ::openat(directory, temporary.c_str(),
                                  O_WRONLY | O_CREAT | O_EXCL |
                                      close_on_exec_flag() | no_follow_flag(),
                                  S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH);
            if (descriptor < 0 && errno != EEXIST) {
                throw std::system_error(errno, std::generic_category(),
                                        "open scope temporary file");
            }
        }
        if (descriptor < 0) {
            throw std::runtime_error(
                "cannot create a unique scope temporary file");
        }

        write_all(descriptor, content);
        sync_descriptor(descriptor, "scope temporary file");
        if (::close(descriptor) != 0) {
            const int error = errno;
            descriptor = -1;
            throw std::system_error(error, std::generic_category(),
                                    "close scope temporary file");
        }
        descriptor = -1;

        validate_output_entry(directory, filename);
        if (::renameat(directory, temporary.c_str(), directory,
                       filename.c_str()) != 0) {
            throw std::system_error(errno, std::generic_category(),
                                    "replace scope output file");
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
                                    "sync scope output directory");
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

}  // namespace

namespace rook {

std::string ScopeSnapshotWriter::serialise(const ViewModel& view) const {
    std::string result = "ROOKSCOPE\t1\nfen\t";
    result += view.position.fen();
    result += "\nlast\t";
    result += canonical_move(view.last_move);
    result += "\ncandidate\t";
    result += canonical_move(view.candidate_move);
    result.push_back('\n');
    return result;
}

void ScopeSnapshotWriter::write(const ViewModel& view,
                                const std::filesystem::path& path) const {
    atomic_write(path, serialise(view));
}

}  // namespace rook
