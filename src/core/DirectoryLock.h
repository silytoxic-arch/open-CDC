#pragma once

#include "core/PathUtil.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <fcntl.h>
#include <filesystem>
#include <span>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace opencdc {

enum class DirectoryLockPolicy { Wait, Try };

/// macOS advisory locks. Always acquire distinct directories in path order.
class DirectoryLock {
public:
    explicit DirectoryLock(const std::filesystem::path& first,
                           const std::filesystem::path& second = {},
                           DirectoryLockPolicy policy = DirectoryLockPolicy::Wait) {
        const std::array paths{first, second};
        acquire(std::span(paths).first(second.empty() ? 1 : paths.size()), policy);
    }

    DirectoryLock(std::span<const std::filesystem::path> directories, DirectoryLockPolicy policy) {
        acquire(directories, policy);
    }

    DirectoryLock(const DirectoryLock&) = delete;
    DirectoryLock& operator=(const DirectoryLock&) = delete;
    ~DirectoryLock() {
        for (const auto fd : descriptors_)
            if (fd >= 0)
                ::close(fd);
    }

    const std::error_code& error() const { return error_; }

    [[nodiscard]] bool holds(int directory) const {
        struct stat target {};
        if (error_ || ::fstat(directory, &target) != 0)
            return false;
        for (const auto fd : descriptors_) {
            struct stat held {};
            if (fd >= 0 && ::fstat(fd, &held) == 0 && held.st_dev == target.st_dev && held.st_ino == target.st_ino)
                return true;
        }
        return false;
    }

private:
    void acquire(std::span<const std::filesystem::path> directories, DirectoryLockPolicy policy) {
        if (std::ranges::any_of(directories, pathContainsNul)) {
            error_ = std::make_error_code(std::errc::invalid_argument);
            return;
        }
        std::vector<std::filesystem::path> ordered;
        ordered.reserve(directories.size());
        for (const auto& path : directories) {
            auto canonical = std::filesystem::canonical(path, error_);
            if (error_)
                return;
            ordered.push_back(std::move(canonical));
        }
        std::ranges::sort(ordered);
        ordered.erase(std::unique(ordered.begin(), ordered.end()), ordered.end());
        descriptors_.reserve(ordered.size());
        for (const auto& path : ordered)
            if (!lock(path, policy))
                return;
    }

    bool lock(const std::filesystem::path& path, DirectoryLockPolicy policy) {
        const int fd = ::open(path.c_str(), O_SEARCH | O_CLOEXEC);
        if (fd < 0) {
            error_ = {errno, std::generic_category()};
            return false;
        }
        if (holds(fd)) {
            ::close(fd);
            return true;
        }
        descriptors_.push_back(fd);
        const int flags = policy == DirectoryLockPolicy::Try ? LOCK_EX | LOCK_NB : LOCK_EX;
        while (::flock(fd, flags) != 0) {
            if (errno != EINTR) {
                error_ = {errno, std::generic_category()};
                return false;
            }
        }
        return true;
    }

    std::vector<int> descriptors_;
    std::error_code error_;
};

} // namespace opencdc
