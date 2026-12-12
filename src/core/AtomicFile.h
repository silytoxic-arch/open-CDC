#pragma once

#include "core/Result.h"

#include <filesystem>
#include <functional>
#include <iosfwd>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace opencdc {

class DirectoryLock;

enum class FileWriteMode {
    StreamOutput, ///< Follow symbolic links and preserve the inode of streams and multiply linked outputs.
    ReplaceEntry, ///< Replace the named regular file or symbolic link after a complete write.
    ReplaceTarget, ///< Follow symbolic links and replace only a regular file.
    ReplaceSingleTarget, ///< Follow symbolic links and replace only a singly linked regular file.
    CreateEntry,  ///< Publish a new file only if the destination has no directory entry.
};

struct WriteFailure {
    std::string_view action;
    std::error_code detail{};
};

struct FileWriteCheck {
    std::filesystem::path target;
    std::optional<std::string_view> contents;
};

/// Return the entries from a project save path to its write target in traversal order.
[[nodiscard]] std::vector<std::filesystem::path>
resolveProjectWriteEntries(const std::filesystem::path& file, FileWriteMode mode, std::error_code& error);
[[nodiscard]] bool hasPendingFilePair(const std::filesystem::path& resolvedProject, std::error_code& error);

/// macOS writer. Errors leave a staged destination unmodified.
[[nodiscard]] std::optional<WriteFailure>
writeFileAtomically(const std::filesystem::path& file, const std::function<void(std::ostream&)>& render,
                    FileWriteMode mode, const FileWriteCheck& check = {});

struct ReportOutput {
    std::filesystem::path file;
    std::function<void(std::ostream&)> render;
};

struct ReportRollbackFailure {
    std::filesystem::path file;
    std::error_code detail;
    std::filesystem::path recoveryFile;
};

struct ReportBatchFailure {
    std::filesystem::path file;
    WriteFailure failure;
    std::vector<ReportRollbackFailure> rollback;
    std::string recoveryError{};
};

enum class ReportRecovery { NoPendingExport, RestoredPrevious, KeptPublished };

/// Recover only the pending batch. The listed files are the public report paths.
[[nodiscard]] Result<ReportRecovery>
recoverReportBatch(const std::filesystem::path& directory, std::span<const std::filesystem::path> files);

/// Stage the reports in a group and roll back completed publications on an error.
/// Streams, multiply linked files and volumes without reversible publication
/// keep the single-file writer's sequential semantics.
[[nodiscard]] std::optional<ReportBatchFailure>
writeReportBatch(const std::filesystem::path& directory, std::span<const ReportOutput> reports);

struct FileUpdate {
    const std::filesystem::path& file;
    std::string_view text;
    FileWriteMode mode;
};

struct PairedWriteFailure {
    bool second;
    WriteFailure failure;
    std::optional<WriteFailure> rollback;
    std::filesystem::path recoveryFile;
};

/// Stage both files before publishing. Restore the first if publishing the
/// second fails. Both updates must target filesystem entries, not streams.
/// The caller holds the second file's directory lock throughout publication.
[[nodiscard]] std::optional<PairedWriteFailure>
writeFilePair(const FileUpdate& first, const FileUpdate& second);

/// Recover interrupted attachments along the project path and return its resolved manifest.
/// Readers can use the previous manifest while an active writer holds the recovery directory.
[[nodiscard]] Result<std::filesystem::path> recoverProjectManifest(const std::filesystem::path& file,
                                                                   const DirectoryLock* heldLocks);

} // namespace opencdc
