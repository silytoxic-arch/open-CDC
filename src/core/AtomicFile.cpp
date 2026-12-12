#include "core/AtomicFile.h"

#include "core/DirectoryLock.h"
#include "core/FilePairRecovery.h"
#include "core/PathUtil.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <cerrno>
#include <copyfile.h>
#include <cstdio>
#include <fcntl.h>
#include <memory>
#include <streambuf>
#include <sys/acl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace opencdc {
namespace {

namespace fs = std::filesystem;
using Render = std::function<void(std::ostream&)>;

std::optional<WriteFailure> writeDirect(const fs::path& file, const Render& render) {
    std::ofstream out(file, std::ios::binary);
    if (!out)
        return WriteFailure{"open", {}};
    render(out);
    out.close();
    if (!out)
        return WriteFailure{"finish writing", {}};
    return std::nullopt;
}

std::error_code lastError() {
    return {errno, std::generic_category()};
}

std::error_code clearExtendedAcl(int fd) {
    const auto empty = ::acl_init(0);
    if (!empty)
        return lastError();
    std::error_code error;
    if (::acl_set_fd_np(fd, empty, ACL_TYPE_EXTENDED) != 0 && errno != ENOTSUP)
        error = lastError();
    ::acl_free(empty);
    return error;
}

bool sameFile(const struct stat& a, const struct stat& b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

// Canonicalize real parents so paths such as missing/../report keep their
// filesystem meaning. Follow a dangling final symlink to its future target.
fs::path streamTarget(fs::path file, std::error_code& error) {
    for (int hop = 0; hop < 40; ++hop) {
        auto existing = fs::canonical(file, error);
        if (!error || error != std::errc::no_such_file_or_directory)
            return existing;
        if (file.filename().empty())
            return {};
        const auto parent = fs::canonical(file.has_parent_path() ? file.parent_path() : fs::path("."), error);
        if (error)
            return {};
        auto target = parent / file.filename();
        const auto link = fs::read_symlink(target, error);
        if (error == std::errc::no_such_file_or_directory) {
            error.clear();
            return target;
        }
        // A regular file may have appeared since canonical() tried it.
        if (error == std::errc::invalid_argument)
            file = std::move(target);
        else if (error)
            return {};
        else
            file = parent / link;
    }
    error = std::make_error_code(std::errc::too_many_symbolic_link_levels);
    return {};
}

bool followsTarget(FileWriteMode mode) {
    return mode == FileWriteMode::StreamOutput || mode == FileWriteMode::ReplaceTarget ||
           mode == FileWriteMode::ReplaceSingleTarget;
}

fs::path writeTarget(const fs::path& file, FileWriteMode mode, std::error_code& error) {
    if (pathContainsNul(file)) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    if (followsTarget(mode))
        return streamTarget(file, error);
    if (file.filename().empty()) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    const auto parent = fs::canonical(file.has_parent_path() ? file.parent_path() : fs::path("."), error);
    if (error)
        return {};
    const auto entry = parent / file.filename();
    const auto status = fs::symlink_status(entry, error);
    if (error == std::errc::no_such_file_or_directory)
        error.clear();
    if (error || !fs::exists(status) || fs::is_symlink(status))
        return entry;
    return fs::canonical(entry, error);
}

template <class Visit>
fs::path walkManifestEntries(fs::path pending, bool allowMissing, std::error_code& error, Visit&& visit) {
    for (int hop = 0; hop < 40; ++hop) {
        auto entry = writeTarget(pending, FileWriteMode::ReplaceEntry, error);
        if (error || !visit(entry))
            return {};

        // A visitor may publish a recovered manifest at this entry.
        const auto link = fs::read_symlink(entry, error);
        if (!error) {
            pending = entry.parent_path() / link;
            continue;
        }
        if (allowMissing && error == std::errc::no_such_file_or_directory) {
            error.clear();
            return entry;
        }
        if (error != std::errc::invalid_argument)
            return {};
        auto target = fs::canonical(entry, error);
        if (error || target == entry)
            return target;
        pending = std::move(target);
    }
    error = std::make_error_code(std::errc::too_many_symbolic_link_levels);
    return {};
}

class FileDescriptor {
public:
    explicit FileDescriptor(int handle) : handle_(handle) {}
    FileDescriptor(const FileDescriptor&) = delete;
    FileDescriptor& operator=(const FileDescriptor&) = delete;
    ~FileDescriptor() {
        if (handle_ != -1)
            ::close(handle_);
    }
    int get() const { return handle_; }
    void release() { handle_ = -1; }

private:
    int handle_;
};

bool unchangedFile(const struct stat& a, const struct stat& b);

class StagedReport {
public:
    explicit StagedReport(int parent) : parent_(parent) {}
    StagedReport(const StagedReport&) = delete;
    StagedReport& operator=(const StagedReport&) = delete;
    ~StagedReport() {
        if (name_.empty() || !stillStaged() || ::unlinkat(parent_, name_.c_str(), 0) == 0)
            return;
        // A previous destination can still have other hard links.
        if (previousAtStage_)
            return;
        // A copied ACL may prohibit deletion of the staging file itself.
        const FileDescriptor file(::openat(parent_, name_.c_str(), O_EVTONLY | O_NOFOLLOW | O_CLOEXEC));
        struct stat current {};
        if (file.get() != -1 && ::fstat(file.get(), &current) == 0 && sameFile(identity_, current) &&
            !clearExtendedAcl(file.get()))
            ::unlinkat(parent_, name_.c_str(), 0);
    }

    int create(mode_t mode) {
        for (int attempt = 0; attempt < 16; ++attempt) {
            auto candidate = ".opencdc-report-" + uniqueToken();
            const int fd = ::openat(parent_, candidate.c_str(), O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC, mode);
            if (fd != -1) {
                name_ = std::move(candidate);
                if (::fstat(fd, &identity_) != 0) {
                    const int saved = errno;
                    ::unlinkat(parent_, name_.c_str(), 0);
                    name_.clear();
                    ::close(fd);
                    errno = saved;
                    return -1;
                }
                return fd;
            }
            if (errno != EEXIST)
                break;
        }
        return -1;
    }

    bool publish(const fs::path& name, bool replacing, FileWriteMode mode) {
        if (!stillStaged()) {
            errno = ESTALE;
            return false;
        }
        if (replacing) {
            if (::renameat(parent_, name_.c_str(), parent_, name.c_str()) != 0)
                return false;
        }
        else if (::renameatx_np(parent_, name_.c_str(), parent_, name.c_str(), RENAME_EXCL) != 0) {
            if (errno != ENOTSUP && errno != EINVAL)
                return false;
            if (mode == FileWriteMode::CreateEntry)
                return ::linkat(parent_, name_.c_str(), parent_, name.c_str(), 0) == 0;
            // Some volumes only support plain rename. Check the final name
            // again to preserve files that have already appeared there.
            struct stat existing {};
            if (::fstatat(parent_, name.c_str(), &existing, AT_SYMLINK_NOFOLLOW) == 0) {
                errno = EEXIST;
                return false;
            }
            if (errno != ENOENT || ::renameat(parent_, name_.c_str(), parent_, name.c_str()) != 0)
                return false;
        }
        name_.clear();
        return true;
    }

    bool publishReversibly(const fs::path& name, bool replacing, const struct stat& previous,
                            const std::string& backupName) {
        const auto installed = identity_;
        if (replacing) {
            if (!stillStaged()) {
                errno = ESTALE;
                return false;
            }
            if (::renameatx_np(parent_, name_.c_str(), parent_, name.c_str(), RENAME_SWAP) != 0) {
                if (errno != ENOTSUP && errno != EINVAL)
                    return false;
                if (!replaceKeepingLink(name, previous, backupName))
                    return false;
            }
            identity_ = previous;
            previousAtStage_ = true;
        }
        else if (!publish(name, false, FileWriteMode::CreateEntry)) {
            return false;
        }
        published_ = installed;
        struct stat current {};
        if (::fstatat(parent_, name.c_str(), &current, AT_SYMLINK_NOFOLLOW) == 0 && sameFile(installed, current))
            published_ = current;
        return true;
    }

    bool restore(const fs::path& name) {
        struct stat current {};
        if (::fstatat(parent_, name.c_str(), &current, AT_SYMLINK_NOFOLLOW) != 0 ||
            !unchangedFile(published_, current) || (previousAtStage_ && !stillStaged())) {
            errno = ESTALE;
            return false;
        }
        if (!previousAtStage_)
            return ::unlinkat(parent_, name.c_str(), 0) == 0;
        if (::renameat(parent_, name_.c_str(), parent_, name.c_str()) != 0)
            return false;
        name_.clear();
        return true;
    }

    std::string retainPrevious() {
        if (previousAtStage_ && stillStaged())
            return std::exchange(name_, {});
        return {};
    }

    std::optional<detail::PendingFileUpdate> pending(const fs::path& target, const struct stat& before) const {
        struct stat current {};
        if (::fstatat(parent_, name_.c_str(), &current, AT_SYMLINK_NOFOLLOW) != 0 || !sameFile(identity_, current))
            return std::nullopt;
        return detail::PendingFileUpdate{target, target.parent_path() / name_,
                                         detail::fileStamp(before), detail::fileStamp(current),
                                         detail::volumeUuid(parent_)};
    }

private:
    bool replaceKeepingLink(const fs::path& name, const struct stat& previous, const std::string& previousName) {
        // HFS+ supports hard links but cannot swap names. Keep a private link
        // to the original inode before replacing its public name.
        if (::linkat(parent_, name.c_str(), parent_, previousName.c_str(), 0) != 0)
            return false;
        struct stat pinned {}, current {};
        const bool expected = ::fstatat(parent_, previousName.c_str(), &pinned, AT_SYMLINK_NOFOLLOW) == 0 &&
            ::fstatat(parent_, name.c_str(), &current, AT_SYMLINK_NOFOLLOW) == 0 &&
            sameFile(previous, pinned) && sameFile(pinned, current) &&
            current.st_size == previous.st_size && current.st_mtimespec.tv_sec == previous.st_mtimespec.tv_sec &&
            current.st_mtimespec.tv_nsec == previous.st_mtimespec.tv_nsec && stillStaged();
        if (expected && ::renameat(parent_, name_.c_str(), parent_, name.c_str()) == 0) {
            name_ = previousName;
            return true;
        }
        const int error = expected ? errno : ESTALE;
        ::unlinkat(parent_, previousName.c_str(), 0);
        errno = error;
        return false;
    }

    bool stillStaged() const {
        struct stat current {};
        return ::fstatat(parent_, name_.c_str(), &current, AT_SYMLINK_NOFOLLOW) == 0 && sameFile(identity_, current);
    }

    int parent_;
    std::string name_;
    struct stat identity_ {};
    struct stat published_ {};
    bool previousAtStage_ = false;
};

// Keep the report renderer streaming while letting a checked descriptor carry
// the staged file through permission copying and close.
class ReportBuffer : public std::streambuf {
public:
    explicit ReportBuffer(std::FILE* file) : file_(file) { reset(); }

protected:
    std::streamsize xsputn(const char* data, std::streamsize count) override {
        if (count < kCapacity)
            return std::streambuf::xsputn(data, count);
        if (!flushPending())
            return 0;
        return static_cast<std::streamsize>(std::fwrite(data, 1, static_cast<std::size_t>(count), file_));
    }
    int_type overflow(int_type ch) override {
        if (!flushPending())
            return traits_type::eof();
        if (!traits_type::eq_int_type(ch, traits_type::eof())) {
            *pptr() = traits_type::to_char_type(ch);
            pbump(1);
        }
        return traits_type::not_eof(ch);
    }
    int sync() override { return flushPending() && std::fflush(file_) == 0 ? 0 : -1; }

private:
    static constexpr std::streamsize kCapacity = 64 * 1024;

    void reset() { setp(buffer_.get(), buffer_.get() + kCapacity); }

    bool flushPending() {
        const auto count = static_cast<std::size_t>(pptr() - pbase());
        if (count != 0 && std::fwrite(pbase(), 1, count, file_) != count)
            return false;
        reset();
        return true;
    }

    std::FILE* file_;
    std::unique_ptr<char[]> buffer_ = std::make_unique_for_overwrite<char[]>(kCapacity);
};

bool unchangedFile(const struct stat& a, const struct stat& b) {
    return sameFile(a, b) && a.st_nlink == b.st_nlink && a.st_size == b.st_size && a.st_flags == b.st_flags &&
           a.st_ctimespec.tv_sec == b.st_ctimespec.tv_sec && a.st_ctimespec.tv_nsec == b.st_ctimespec.tv_nsec;
}

bool matchesContents(int directory, const fs::path& name, const struct stat& before, std::string_view expected) {
    if (!std::cmp_equal(before.st_size, expected.size()))
        return false;
    const FileDescriptor input(::openat(directory, name.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    struct stat current {};
    if (input.get() < 0 || ::fstat(input.get(), &current) != 0 || !unchangedFile(before, current))
        return false;
    std::array<char, 4096> buffer{};
    while (!expected.empty()) {
        const auto count = ::read(input.get(), buffer.data(), std::min(buffer.size(), expected.size()));
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            return false;
        const auto length = static_cast<std::size_t>(count);
        if (std::string_view(buffer.data(), length) != expected.substr(0, length))
            return false;
        expected.remove_prefix(length);
    }
    return ::fstat(input.get(), &current) == 0 && unchangedFile(before, current);
}

struct Publication {
    StagedReport& staged;
    const fs::path& target;
    const fs::path& name;
    const struct stat& before;
    bool replacing;
    FileWriteMode mode;
    std::function<bool()> current;

    std::optional<WriteFailure> publish(const std::string& backupName = {}) {
        if (!current())
            return WriteFailure{"replace changed"};
        const bool published = backupName.empty() ? staged.publish(name, replacing, mode)
                                                  : staged.publishReversibly(name, replacing, before, backupName);
        if (!published)
            return WriteFailure{"publish", lastError()};
        return std::nullopt;
    }
};

std::optional<WriteFailure> writeAtomic(const fs::path& file, const Render& render, FileWriteMode mode,
                                        const auto& finish, bool privateNew = false,
                                        const FileWriteCheck& check = {}) {
    if (pathContainsNul(file) || pathContainsNul(check.target))
        return WriteFailure{"use path containing NUL for", std::make_error_code(std::errc::invalid_argument)};
    std::error_code error;
    const auto target = writeTarget(file, mode, error);
    if (error)
        return WriteFailure{"open", error};
    if (!check.target.empty() && target != check.target)
        return WriteFailure{"replace changed"};
    const auto name = target.filename();
    if (name.empty()) {
        if (mode == FileWriteMode::StreamOutput)
            return writeDirect(file, render);
        return WriteFailure{"replace", std::make_error_code(std::errc::invalid_argument)};
    }
    const auto directory = target.parent_path();
    const FileDescriptor parent(::open(directory.c_str(), O_SEARCH | O_CLOEXEC));
    if (parent.get() == -1)
        return WriteFailure{"open", lastError()};

    struct stat before {};
    const bool replacing = ::fstatat(parent.get(), name.c_str(), &before, AT_SYMLINK_NOFOLLOW) == 0;
    if (!replacing && errno != ENOENT)
        return WriteFailure{"open", lastError()};
    if (replacing && mode == FileWriteMode::CreateEntry)
        return WriteFailure{"create", std::make_error_code(std::errc::file_exists)};
    const bool symbolic = replacing && S_ISLNK(before.st_mode);
    const bool regular = replacing && S_ISREG(before.st_mode);
    if ((symbolic && followsTarget(mode)) ||
        (regular && mode == FileWriteMode::ReplaceSingleTarget && before.st_nlink != 1))
        return WriteFailure{"replace changed"};
    if (check.contents && (!regular || !matchesContents(parent.get(), name, before, *check.contents)))
        return WriteFailure{"replace changed"};
    // Replacing the inode would disconnect other hard links. Pipes and device
    // files also need their original descriptor semantics.
    if (replacing && mode == FileWriteMode::StreamOutput && (!regular || before.st_nlink != 1))
        return writeDirect(file, render);
    if (replacing && (!regular && !symbolic))
        return WriteFailure{"replace", std::make_error_code(std::errc::invalid_argument)};
    if (replacing && (before.st_flags & (UF_IMMUTABLE | UF_APPEND | SF_IMMUTABLE | SF_APPEND | SF_NOUNLINK)))
        return WriteFailure{"open", std::make_error_code(std::errc::operation_not_permitted)};

    // A writable open alone decompresses the original inode. For compressed
    // files, check write permission separately and hold a read-only snapshot.
    const bool compressed = regular && (before.st_flags & UF_COMPRESSED);
    if (compressed && ::faccessat(parent.get(), name.c_str(), W_OK, AT_EACCESS | AT_SYMLINK_NOFOLLOW) != 0)
        return WriteFailure{"open", lastError()};
    const int openMode = compressed ? O_RDONLY : O_WRONLY;
    const FileDescriptor original(regular ? ::openat(parent.get(), name.c_str(),
                                                     openMode | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC) : -1);
    if (regular && original.get() == -1)
        return WriteFailure{"open", lastError()};
    struct stat current {};
    if (regular && (::fstat(original.get(), &current) != 0 || !unchangedFile(before, current)))
        return WriteFailure{"replace changed"};

    StagedReport staged(parent.get());
    FileDescriptor output(staged.create(regular || privateNew ? 0600 : 0666));
    if (output.get() == -1)
        return WriteFailure{"stage", lastError()};
    if (regular || privateNew) {
        // Preserve the old file's ACL even if the directory now supplies
        // different inheritance for newly created files.
        if (const auto aclError = clearExtendedAcl(output.get()))
            return WriteFailure{"preserve access for", aclError};
    }
    if (privateNew && ::fchmod(output.get(), 0600) != 0)
        return WriteFailure{"protect pending attachment for", lastError()};
    if (regular) {
        // Without COPYFILE_DATA, copyfile skips the hidden compression payload.
        if (::fcopyfile(original.get(), output.get(), nullptr, COPYFILE_METADATA) != 0)
            return WriteFailure{"copy metadata for", lastError()};
        struct stat copied {};
        if (::fstat(output.get(), &copied) != 0 || copied.st_uid != before.st_uid ||
            copied.st_gid != before.st_gid || (copied.st_mode & 0777) != (before.st_mode & 0777))
            return WriteFailure{"preserve permissions for"};
        if (compressed && ((copied.st_flags & UF_COMPRESSED) || copied.st_size != 0))
            return WriteFailure{"stage uncompressed contents for"};
    }

    std::unique_ptr<std::FILE, decltype(&std::fclose)> stream(::fdopen(output.get(), "wb"), &std::fclose);
    if (!stream)
        return WriteFailure{"stage", lastError()};
    output.release();
    ReportBuffer buffer(stream.get());
    std::ostream out(&buffer);
    render(out);
    out.flush();
    const bool writeFailed = !out || std::ferror(stream.get());
    const bool closeFailed = std::fclose(stream.release()) != 0;
    if (writeFailed || closeFailed)
        return WriteFailure{"finish writing"};

    Publication publication{staged, target, name, before, replacing, mode, [&] {
        struct stat openedParent {}, visibleParent {};
        return writeTarget(file, mode, error) == target && ::fstat(parent.get(), &openedParent) == 0 &&
               ::stat(directory.c_str(), &visibleParent) == 0 && sameFile(openedParent, visibleParent) &&
               (!replacing || (::fstatat(parent.get(), name.c_str(), &current, AT_SYMLINK_NOFOLLOW) == 0 &&
                               unchangedFile(before, current)));
    }};
    return finish(publication);
}

std::optional<ReportBatchFailure> publishReports(std::span<const ReportOutput> reports,
                                                const std::vector<Publication*>& staged,
                                                const fs::path& journal, bool& registered) {
    std::vector<detail::PendingReport> pending;
    pending.reserve(staged.size());
    for (std::size_t i = 0; i < staged.size(); ++i) {
        const auto& report = *staged[i];
        const auto record = report.staged.pending(report.target, report.before);
        if (!record || !report.current())
            return ReportBatchFailure{reports[i].file, {"record staged CSV file"}, {}};
        pending.push_back({*record, report.target.parent_path() / (".opencdc-report-" + uniqueToken())});
    }
    const auto directory = journal.parent_path();
    const FileDescriptor directoryFd(::open(directory.c_str(), O_SEARCH | O_NOFOLLOW | O_CLOEXEC));
    if (directoryFd.get() < 0)
        return ReportBatchFailure{directory, {"open CSV publication directory for", lastError()}, {}};
    const auto text = detail::encodePendingReports(pending, directory, directoryFd.get());
    if (!text)
        return ReportBatchFailure{directory, {"inspect CSV publication directory for", lastError()}, {}};
    const auto journalError = writeAtomic(journal, [&](std::ostream& out) { out << *text; }, FileWriteMode::CreateEntry,
                                         [](Publication& publication) { return publication.publish(); }, true);
    if (journalError)
        return ReportBatchFailure{journal, *journalError, {}};
    registered = true;

    for (std::size_t i = 0; i < staged.size(); ++i) {
        const auto failure = staged[i]->publish(toUtf8(pending[i].backup.filename()));
        if (!failure)
            continue;
        ReportBatchFailure result{reports[i].file, *failure, {}};
        while (i > 0) {
            auto& report = *staged[--i];
            if (report.staged.restore(report.name))
                continue;
            const auto error = lastError();
            const auto saved = report.staged.retainPrevious();
            result.rollback.push_back({reports[i].file, error,
                                       saved.empty() ? fs::path{} : report.target.parent_path() / saved});
        }
        return result;
    }
    return std::nullopt;
}

std::optional<ReportBatchFailure> stageReports(std::span<const ReportOutput> reports,
                                              std::span<const fs::path> targets, std::vector<Publication*>& staged,
                                              const fs::path& journal, bool& registered) {
    if (staged.size() == reports.size())
        return publishReports(reports, staged, journal, registered);
    const auto& report = reports[staged.size()];
    const FileWriteCheck check{targets[staged.size()], {}};
    std::optional<ReportBatchFailure> failure;
    // Keep each staged file and its directory descriptor alive through publication.
    const auto error = writeAtomic(report.file, report.render, FileWriteMode::ReplaceSingleTarget,
        [&](Publication& publication) -> std::optional<WriteFailure> {
            staged.push_back(&publication);
            failure = stageReports(reports, targets, staged, journal, registered);
            staged.pop_back();
            return std::nullopt;
        }, false, check);
    if (error)
        return ReportBatchFailure{report.file, *error, {}};
    return failure;
}

std::optional<ReportBatchFailure> writeReportsSequentially(std::span<const ReportOutput> reports) {
    for (const auto& report : reports)
        if (const auto error = writeFileAtomically(report.file, report.render, FileWriteMode::StreamOutput))
            return ReportBatchFailure{report.file, *error, {}};
    return std::nullopt;
}

std::optional<WriteFailure> resolveReportTarget(const fs::path& file, const fs::path& journal, fs::path& target) {
    std::error_code error;
    target = streamTarget(file, error);
    if (error)
        return WriteFailure{"open", error};
    if (target == journal)
        return WriteFailure{"use reserved CSV publication journal for"};
    return std::nullopt;
}

Diagnostic reportRecoveryError(const fs::path& path, WriteFailure failure) {
    auto message = "cannot " + std::string(failure.action) + " '" + toUtf8(path) + "'";
    if (failure.detail)
        message += ": " + failure.detail.message();
    return {"CSV-RECOVER", Severity::Error, std::move(message), {}, {}};
}

} // namespace

std::vector<fs::path> resolveProjectWriteEntries(const fs::path& file, FileWriteMode mode, std::error_code& error) {
    if (!followsTarget(mode)) {
        auto entry = writeTarget(file, mode, error);
        if (error)
            return {};
        return {std::move(entry)};
    }
    std::vector<fs::path> entries;
    walkManifestEntries(file, true, error, [&](const fs::path& entry) {
        entries.push_back(entry);
        return true;
    });
    if (error)
        return {};
    return entries;
}

bool hasPendingFilePair(const fs::path& resolvedProject, std::error_code& error) {
    return !detail::locateJournal(resolvedProject, error).empty();
}

std::optional<WriteFailure> writeFileAtomically(const fs::path& file, const Render& render,
                                               FileWriteMode mode, const FileWriteCheck& check) {
    return writeAtomic(file, render, mode, [](Publication& staged) { return staged.publish(); }, false, check);
}

Result<ReportRecovery> recoverReportBatch(const fs::path& directory, std::span<const fs::path> files) {
    if (pathContainsNul(directory))
        return reportRecoveryError(directory, {"use path containing NUL for", std::make_error_code(std::errc::invalid_argument)});
    for (const auto& file : files)
        if (pathContainsNul(file))
            return reportRecoveryError(file, {"use path containing NUL for", std::make_error_code(std::errc::invalid_argument)});
    std::error_code error;
    const auto root = fs::canonical(directory, error);
    if (error)
        return reportRecoveryError(directory, {"open CSV output directory", error});
    const DirectoryLock lock(root, {}, DirectoryLockPolicy::Try);
    if (lock.error())
        return reportRecoveryError(directory, {"lock CSV output directory", lock.error()});

    const auto journal = detail::reportJournalPath(root);
    const auto status = fs::symlink_status(journal, error);
    if (status.type() == fs::file_type::not_found)
        return ReportRecovery::NoPendingExport;
    if (error)
        return reportRecoveryError(journal, {"inspect CSV publication journal", error});
    std::vector<fs::path> targets(files.size());
    for (std::size_t i = 0; i < files.size(); ++i)
        if (const auto failure = resolveReportTarget(files[i], journal, targets[i]))
            return reportRecoveryError(files[i], *failure);
    return detail::recoverPendingReports(journal, targets);
}

std::optional<ReportBatchFailure> writeReportBatch(const fs::path& directory, std::span<const ReportOutput> reports) {
    if (reports.empty())
        return std::nullopt;
    if (pathContainsNul(directory))
        return ReportBatchFailure{directory, {"use path containing NUL for", std::make_error_code(std::errc::invalid_argument)}, {}};
    for (const auto& report : reports)
        if (pathContainsNul(report.file))
            return ReportBatchFailure{report.file, {"use path containing NUL for", std::make_error_code(std::errc::invalid_argument)}, {}};
    std::error_code directoryError;
    const auto root = fs::canonical(directory, directoryError);
    if (directoryError)
        return ReportBatchFailure{directory, {"open", directoryError}, {}};
    const DirectoryLock lock(root, {}, DirectoryLockPolicy::Try);
    if (lock.error())
        return ReportBatchFailure{directory, {"lock output directory for", lock.error()}, {}};
    const auto journal = detail::reportJournalPath(root);
    std::vector<fs::path> targets;
    targets.reserve(reports.size());
    for (const auto& report : reports) {
        fs::path target;
        if (const auto failure = resolveReportTarget(report.file, journal, target))
            return ReportBatchFailure{report.file, *failure, {}};
        targets.push_back(std::move(target));
    }
    if (const auto recovery = detail::recoverPendingReports(journal, targets); !recovery)
        return ReportBatchFailure{journal, {}, {}, recovery.error().message};

    bool useStreams = false;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const auto& report = reports[i];
        const auto& target = targets[i];
        struct stat status {};
        if (::stat(target.c_str(), &status) != 0) {
            if (errno == ENOENT)
                continue;
            return ReportBatchFailure{report.file, {"open", lastError()}, {}};
        }
        if (S_ISREG(status.st_mode)) {
            useStreams = useStreams || status.st_nlink != 1;
        } else if (S_ISFIFO(status.st_mode) || S_ISCHR(status.st_mode) || S_ISBLK(status.st_mode)) {
            useStreams = true;
        } else {
            return ReportBatchFailure{report.file, {"open", std::make_error_code(std::errc::invalid_argument)}, {}};
        }
    }
    if (useStreams)
        return writeReportsSequentially(reports);
    std::vector<Publication*> staged;
    staged.reserve(reports.size());
    bool registered = false;
    auto failure = stageReports(reports, targets, staged, journal, registered);
    if (registered && (!failure || failure->rollback.empty())) {
        if (const auto recovery = detail::recoverPendingReports(journal, targets); !recovery)
            return ReportBatchFailure{journal, {}, {}, recovery.error().message};
    }
    // Some volumes, such as ExFAT, cannot keep the old inode for rollback.
    // Once all prior publications have been restored, retain the single-file writer there.
    if (failure && failure->failure.action == "publish" && failure->rollback.empty() &&
        (failure->failure.detail == std::errc::not_supported ||
         failure->failure.detail == std::errc::operation_not_supported))
        return writeReportsSequentially(reports);
    return failure;
}

std::optional<PairedWriteFailure> writeFilePair(const FileUpdate& first, const FileUpdate& second) {
    if (pathContainsNul(first.file) || pathContainsNul(second.file))
        return PairedWriteFailure{!pathContainsNul(first.file),
            {"use path containing NUL for", std::make_error_code(std::errc::invalid_argument)}, {}, {}};
    if (first.mode == FileWriteMode::StreamOutput || second.mode == FileWriteMode::StreamOutput)
        return PairedWriteFailure{false, {"stage", std::make_error_code(std::errc::invalid_argument)}, {}, {}};
    std::optional<PairedWriteFailure> failure;
    fs::path registered;
    struct stat recordIdentity {};
    const auto firstError = writeAtomic(first.file, [&](std::ostream& out) { out << first.text; }, first.mode,
        [&](Publication& a) -> std::optional<WriteFailure> {
            const auto secondError = writeAtomic(second.file, [&](std::ostream& out) { out << second.text; }, second.mode,
                [&](Publication& b) -> std::optional<WriteFailure> {
                    if (!b.current()) {
                        failure = PairedWriteFailure{true, {"replace changed"}, {}, {}};
                        return std::nullopt;
                    }
                    const auto firstPending = a.staged.pending(a.target, a.before);
                    const auto secondPending = b.staged.pending(b.target, b.before);
                    if (!firstPending || !secondPending) {
                        failure = PairedWriteFailure{!secondPending, {"record staged file"}, {}, {}};
                        return std::nullopt;
                    }
                    const auto backup = ".opencdc-report-" + uniqueToken();
                    const auto record = detail::encodePendingPair(
                        {*firstPending, *secondPending, a.target.parent_path() / backup});
                    const auto journal = detail::journalPath(b.target);
                    const auto journalFailure = writeAtomic(journal, [&](std::ostream& out) { out << record; },
                        FileWriteMode::CreateEntry, [](Publication& p) { return p.publish(); }, true);
                    if (journalFailure) {
                        failure = PairedWriteFailure{true, {"record pending attachment for", journalFailure->detail}, {}, {}};
                        return std::nullopt;
                    }
                    if (::lstat(journal.c_str(), &recordIdentity) != 0 || !S_ISREG(recordIdentity.st_mode)) {
                        failure = PairedWriteFailure{true, {"verify pending attachment for"}, {}, {}};
                        return std::nullopt;
                    }
                    registered = journal;
                    if (const auto error = a.publish(backup)) {
                        failure = PairedWriteFailure{false, *error, {}, {}};
                    }
                    else if (const auto secondFailure = b.publish()) {
                        failure = PairedWriteFailure{true, *secondFailure, {}, {}};
                        if (!a.staged.restore(a.name)) {
                            failure->rollback = WriteFailure{"restore", lastError()};
                            const auto previous = a.staged.retainPrevious();
                            if (!previous.empty())
                                failure->recoveryFile = a.target.parent_path() / previous;
                        }
                    }
                    return std::nullopt;
                });
            if (secondError)
                failure = PairedWriteFailure{true, *secondError, {}, {}};
            return std::nullopt;
        });
    // The stages have been cleaned by the time an ordinary transaction drops
    // its journal. An interruption during cleanup can therefore be recovered.
    struct stat currentRecord {};
    if (!registered.empty() && (!failure || !failure->rollback) &&
        ::lstat(registered.c_str(), &currentRecord) == 0 && sameFile(recordIdentity, currentRecord))
        ::unlink(registered.c_str());
    if (firstError)
        return PairedWriteFailure{false, *firstError, {}, {}};
    return failure;
}

Result<fs::path> recoverProjectManifest(const fs::path& file, const DirectoryLock* heldLocks) {
    std::error_code error;
    std::string recovery;
    auto target = walkManifestEntries(file, false, error, [&](const fs::path& entry) {
        recovery = detail::recoverPendingPair(entry, heldLocks);
        return recovery.empty();
    });
    if (!recovery.empty())
        return Diagnostic{"PRJ-RECOVER", Severity::Error, std::move(recovery), {toUtf8(file), 0, 0}, {}};
    if (error)
        return Diagnostic{"PRJ-OPEN", Severity::Error, "cannot open project file", {toUtf8(file), 0, 0}, {}};
    return target;
}

} // namespace opencdc
