#pragma once

#include "core/AtomicFile.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <system_error>

struct stat;

namespace opencdc::detail {

struct FileStamp {
    std::uint64_t device = 0;
    std::uint64_t inode = 0;
    std::uint64_t size = 0;
    std::int64_t seconds = 0;
    std::int64_t nanoseconds = 0;
    std::int64_t changedSeconds = 0;
    std::int64_t changedNanoseconds = 0;

    bool operator==(const FileStamp&) const = default;
    bool sameData(const FileStamp& other) const;
};

FileStamp fileStamp(const struct stat& state);

struct PendingFileUpdate {
    std::filesystem::path target;
    std::filesystem::path stage;
    FileStamp before;
    FileStamp after;
    std::string volume;
};

struct PendingFilePair {
    PendingFileUpdate first;
    PendingFileUpdate second;
    std::filesystem::path firstBackup;
};

struct PendingReport {
    PendingFileUpdate update;
    std::filesystem::path backup;
};

std::filesystem::path journalPath(const std::filesystem::path& project);
std::filesystem::path locateJournal(const std::filesystem::path& project, std::error_code& error);
std::string volumeUuid(int directory);
std::string encodePendingPair(const PendingFilePair& pair);
std::string recoverPendingPair(const std::filesystem::path& project, const DirectoryLock* heldLocks);

std::filesystem::path reportJournalPath(const std::filesystem::path& directory);
std::optional<std::string> encodePendingReports(std::span<const PendingReport> reports,
                                                const std::filesystem::path& directory, int directoryFd);
Result<ReportRecovery> recoverPendingReports(const std::filesystem::path& journal,
                                             std::span<const std::filesystem::path> targets);

} // namespace opencdc::detail
