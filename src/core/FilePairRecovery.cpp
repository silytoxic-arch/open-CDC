#include "core/FilePairRecovery.h"

#include "core/DirectoryLock.h"
#include "core/PathUtil.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <iomanip>
#include <optional>
#include <set>
#include <sstream>
#include <sys/acl.h>
#include <sys/attr.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace opencdc::detail {
namespace {

namespace fs = std::filesystem;
constexpr std::string_view kHeader = "opencdc-waiver-attachment-2";
constexpr std::string_view kLegacyHeader = "opencdc-waiver-attachment-1";
constexpr std::string_view kReportHeader = "opencdc-csv-publication-2";
constexpr std::string_view kLegacyReportHeader = "opencdc-csv-publication-1";
constexpr std::string_view kStagePrefix = ".opencdc-report-";
constexpr std::string_view kJournalPrefix = ".opencdc-waiver-attachment-";
constexpr std::string_view kHex = "0123456789abcdef";

class Descriptor {
public:
    explicit Descriptor(int fd) : fd_(fd) {}
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    ~Descriptor() {
        if (fd_ >= 0)
            ::close(fd_);
    }
    int get() const { return fd_; }

private:
    int fd_;
};

std::string systemError(std::string_view action, const fs::path& path) {
    const auto error = std::error_code(errno, std::generic_category());
    return std::string(action) + " '" + toUtf8(path) + "': " + error.message();
}

void encodeStamp(std::ostream& out, const FileStamp& stamp) {
    out << stamp.device << ' ' << stamp.inode << ' ' << stamp.size << ' '
        << stamp.seconds << ' ' << stamp.nanoseconds << ' ' << stamp.changedSeconds << ' '
        << stamp.changedNanoseconds << '\n';
}

bool decodeStamp(std::istream& in, FileStamp& stamp) {
    return static_cast<bool>(in >> stamp.device >> stamp.inode >> stamp.size >> stamp.seconds >> stamp.nanoseconds
                                >> stamp.changedSeconds >> stamp.changedNanoseconds);
}

void encodeUpdate(std::ostream& out, const PendingFileUpdate& update) {
    out << std::quoted(toUtf8(update.target)) << '\n' << std::quoted(toUtf8(update.stage)) << '\n';
    encodeStamp(out, update.before);
    encodeStamp(out, update.after);
    out << std::quoted(update.volume) << '\n';
}

bool validVolumeUuid(std::string_view volume) {
    return volume.empty() || (volume.size() == 32 && volume.find_first_not_of(kHex) == std::string_view::npos);
}

bool decodeUpdate(std::istream& in, PendingFileUpdate& update, bool legacy) {
    std::string target, stage;
    if (!(in >> std::quoted(target) >> std::quoted(stage)) || !decodeStamp(in, update.before) ||
        !decodeStamp(in, update.after))
        return false;
    if (!legacy && !(in >> std::quoted(update.volume)))
        return false;
    if (!validVolumeUuid(update.volume))
        return false;
    update.target = fromUtf8(target);
    update.stage = fromUtf8(stage);
    return true;
}

bool privateStage(const fs::path& stage, const fs::path& target) {
    if (stage.parent_path() != target.parent_path() || stage == target)
        return false;
    auto name = toUtf8(stage.filename());
    if (!name.starts_with(kStagePrefix))
        return false;
    const auto token = std::string_view(name).substr(kStagePrefix.size());
    return token.size() >= 18 && token[16] == '_' &&
           token.substr(0, 16).find_first_not_of(kHex) == std::string_view::npos &&
           token.substr(17).find_first_not_of("0123456789") == std::string_view::npos;
}

bool cleanAbsolutePath(const fs::path& path) {
    return path.is_absolute() && path.lexically_normal() == path &&
           !pathContainsNul(path) && !path.filename().empty();
}

std::optional<PendingFilePair> decodePendingPair(std::string text) {
    std::istringstream in(std::move(text));
    PendingFilePair pair;
    std::string header, backup;
    if (!std::getline(in, header) || (header != kHeader && header != kLegacyHeader))
        return std::nullopt;
    const bool legacy = header == kLegacyHeader;
    if (!decodeUpdate(in, pair.first, legacy) || !decodeUpdate(in, pair.second, legacy) ||
        !(in >> std::quoted(backup)))
        return std::nullopt;
    pair.firstBackup = fromUtf8(backup);
    in >> std::ws;
    const auto& project = pair.second.target;
    if (!in.eof() || !cleanAbsolutePath(project) || !cleanAbsolutePath(pair.first.target) ||
        pair.first.target == project || pair.first.after.inode == 0 || pair.second.after.inode == 0 ||
        pair.second.before.inode == 0 || !privateStage(pair.first.stage, pair.first.target) ||
        !privateStage(pair.firstBackup, pair.first.target) || !privateStage(pair.second.stage, project) ||
        pair.first.stage == pair.firstBackup || pair.first.stage == pair.second.stage ||
        pair.firstBackup == pair.second.stage || pair.first.stage == project || pair.firstBackup == project ||
        pair.first.target == pair.second.stage)
        return std::nullopt;
    return pair;
}

std::optional<FileStamp> inspect(const fs::path& path, bool regular, int directory = AT_FDCWD) {
    struct stat state {};
    if (::fstatat(directory, path.c_str(), &state, AT_SYMLINK_NOFOLLOW) != 0) {
        if (errno == ENOENT)
            return FileStamp{};
        return std::nullopt;
    }
    if (regular && !S_ISREG(state.st_mode)) {
        errno = ESTALE;
        return std::nullopt;
    }
    return fileStamp(state);
}

std::string removeStage(const fs::path& stage, const FileStamp& after, const FileStamp& before = {},
                        int directory = AT_FDCWD) {
    const auto name = directory == AT_FDCWD ? stage : stage.filename();
    const auto found = inspect(name, true, directory);
    if (found && found->inode == 0)
        return {};
    if (!found)
        return systemError("cannot inspect staged file", stage);
    if (!found->sameData(after) && !found->sameData(before))
        return "staged file changed: '" + toUtf8(stage) + "'";
    if (::unlinkat(directory, name.c_str(), 0) == 0)
        return {};
    // Only our newly staged inode may have its copied ACL cleared. An
    // original file saved as a hard link can still have external aliases.
    if (found->sameData(after)) {
        const Descriptor fd(::openat(directory, name.c_str(), O_EVTONLY | O_NOFOLLOW | O_CLOEXEC));
        struct stat state {};
        if (fd.get() >= 0 && ::fstat(fd.get(), &state) == 0 && fileStamp(state).sameData(after)) {
            const auto acl = ::acl_init(0);
            if (acl) {
                const bool cleared = ::acl_set_fd_np(fd.get(), acl, ACL_TYPE_EXTENDED) == 0;
                ::acl_free(acl);
                if (cleared) {
                    const auto current = inspect(name, true, directory);
                    if (current && current->sameData(*found) && ::unlinkat(directory, name.c_str(), 0) == 0)
                        return {};
                }
            }
        }
    }
    return systemError("cannot remove staged file", stage);
}

std::string bindMountedVolume(PendingFileUpdate& update, int directory, const std::string& kind = "attachment") {
    if (update.volume.empty())
        return {}; // Legacy journals and volumes without UUIDs retain the original device check.
    if (volumeUuid(directory) != update.volume)
        return kind + " volume changed: '" + toUtf8(update.target.parent_path()) + "'";

    struct stat state {};
    if (::fstat(directory, &state) != 0)
        return systemError("cannot inspect " + kind + " volume", update.target.parent_path());
    // The mount's device number may change while the recorded volume and
    // files remain the same. Keep all later file checks on the current mount.
    update.after.device = static_cast<std::uint64_t>(state.st_dev);
    if (update.before.inode != 0)
        update.before.device = update.after.device;
    return {};
}

struct StoredPair {
    PendingFilePair pair;
    FileStamp identity;
};

struct JournalData {
    std::string text;
    FileStamp identity;
};

std::optional<JournalData> readJournal(int fd, const fs::path& journal, const std::string& kind, std::string& error) {
    struct stat state {};
    if (::fstat(fd, &state) != 0) {
        error = systemError("cannot inspect " + kind + " journal", journal);
        return std::nullopt;
    }
    if (!S_ISREG(state.st_mode) || state.st_nlink != 1 || state.st_uid != ::geteuid() ||
        (state.st_mode & 0077) != 0 || state.st_size < 0 || state.st_size > 65536) {
        error = "invalid " + kind + " journal: '" + toUtf8(journal) + "'";
        return std::nullopt;
    }
    std::string text;
    std::array<char, 4096> buffer{};
    for (;;) {
        const auto count = ::read(fd, buffer.data(), buffer.size());
        if (count == 0)
            break;
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0 || text.size() + static_cast<std::size_t>(count) > 65536) {
            error = "cannot read " + kind + " journal: '" + toUtf8(journal) + "'";
            return std::nullopt;
        }
        text.append(buffer.data(), static_cast<std::size_t>(count));
    }
    const auto identity = fileStamp(state);
    if (::fstat(fd, &state) != 0 || fileStamp(state) != identity) {
        error = kind + " journal changed during read: '" + toUtf8(journal) + "'";
        return std::nullopt;
    }
    return JournalData{std::move(text), identity};
}

std::optional<StoredPair> readPendingRecord(int fd, const fs::path& journal, std::string& error) {
    auto data = readJournal(fd, journal, "attachment", error);
    if (!data)
        return std::nullopt;
    auto pending = decodePendingPair(std::move(data->text));
    if (!pending || journalPath(pending->second.target) != journal) {
        error = "invalid attachment journal: '" + toUtf8(journal) + "'";
        return std::nullopt;
    }
    return StoredPair{std::move(*pending), data->identity};
}

} // namespace

FileStamp fileStamp(const struct stat& state) {
    return {static_cast<std::uint64_t>(state.st_dev), static_cast<std::uint64_t>(state.st_ino),
            static_cast<std::uint64_t>(state.st_size), state.st_mtimespec.tv_sec, state.st_mtimespec.tv_nsec,
            state.st_ctimespec.tv_sec, state.st_ctimespec.tv_nsec};
}

bool FileStamp::sameData(const FileStamp& other) const {
    return device == other.device && inode == other.inode && size == other.size &&
           seconds == other.seconds && nanoseconds == other.nanoseconds;
}

fs::path journalPath(const fs::path& project) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const auto ch : toUtf8(project.filename())) {
        hash ^= static_cast<unsigned char>(ch);
        hash *= 1099511628211ULL;
    }
    std::ostringstream name;
    name << kJournalPrefix << std::hex << hash;
    return project.parent_path() / name.str();
}

fs::path locateJournal(const fs::path& project, std::error_code& error) {
    if (pathContainsNul(project)) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    const auto direct = journalPath(project);
    const auto status = fs::symlink_status(direct, error);
    if (error == std::errc::no_such_file_or_directory)
        error.clear();
    if (error || fs::exists(status))
        return error ? fs::path{} : direct;
    const auto projectStatus = fs::symlink_status(project, error);
    if (error == std::errc::no_such_file_or_directory)
        error.clear();
    if (error || !fs::is_symlink(projectStatus))
        return {};

    // The journal name uses the spelling used by the interrupted process.
    // A case-insensitive filesystem can expose the same symlink under a
    // different spelling without canonicalizing its final directory entry.
    const auto actual = inspect(project, false);
    if (!actual || actual->inode == 0)
        return {};
    fs::path matched;
    for (fs::directory_iterator it(project.parent_path(), error), end; !error && it != end; it.increment(error)) {
        const auto& path = it->path();
        if (!toUtf8(path.filename()).starts_with(kJournalPrefix))
            continue;
        const Descriptor fd(::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
        if (fd.get() < 0)
            continue;
        std::string ignored;
        auto entry = readPendingRecord(fd.get(), path, ignored);
        if (entry && entry->pair.second.target.parent_path() == project.parent_path() &&
            inspect(entry->pair.second.target, false) == actual) {
            if (!matched.empty()) {
                error = std::make_error_code(std::errc::file_exists);
                return {};
            }
            matched = path;
        }
    }
    return error ? fs::path{} : matched;
}

std::string volumeUuid(int directory) {
    struct attrlist attributes {};
    attributes.bitmapcount = ATTR_BIT_MAP_COUNT;
    attributes.volattr = ATTR_VOL_INFO | ATTR_VOL_UUID;
    struct {
        std::uint32_t length;
        std::array<unsigned char, 16> uuid;
    } reply {};
    if (::fgetattrlist(directory, &attributes, &reply, sizeof(reply), 0) != 0 || reply.length != sizeof(reply) ||
        reply.uuid == std::array<unsigned char, 16>{})
        return {};
    std::string id;
    id.reserve(32);
    for (const auto byte : reply.uuid) {
        id.push_back(kHex[byte >> 4U]);
        id.push_back(kHex[byte & 15U]);
    }
    return id;
}

std::string encodePendingPair(const PendingFilePair& pair) {
    std::ostringstream out;
    out << kHeader << '\n';
    encodeUpdate(out, pair.first);
    encodeUpdate(out, pair.second);
    out << std::quoted(toUtf8(pair.firstBackup)) << '\n';
    return std::move(out).str();
}

std::string recoverPendingPair(const fs::path& project, const DirectoryLock* heldLocks) {
    std::error_code locateError;
    const auto journal = locateJournal(project, locateError);
    if (locateError)
        return "cannot inspect attachment journal for '" + toUtf8(project) + "': " + locateError.message();
    if (journal.empty())
        return {};
    const Descriptor directory(::open(project.parent_path().c_str(), O_SEARCH | O_CLOEXEC));
    if (directory.get() < 0)
        return systemError("cannot open project directory", project.parent_path());
    const bool alreadyLocked = heldLocks && heldLocks->holds(directory.get());
    if (!alreadyLocked && ::flock(directory.get(), LOCK_EX | LOCK_NB) != 0) {
        // Readers can continue using the previous manifest during publication.
        if (errno == EWOULDBLOCK && !heldLocks)
            return {};
        return systemError("cannot lock project directory", project.parent_path());
    }
    const Descriptor record(::openat(directory.get(), journal.filename().c_str(),
                                     O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    if (record.get() < 0)
        return errno == ENOENT ? std::string{} : systemError("cannot read attachment journal", journal);
    std::string readError;
    auto stored = readPendingRecord(record.get(), journal, readError);
    if (!stored)
        return readError;
    auto* pending = &stored->pair;
    const auto& destination = pending->second.target;
    if (destination != project) {
        const auto actual = inspect(project, false);
        if (destination.parent_path() != project.parent_path() || !actual || actual->inode == 0 ||
            inspect(destination, false) != actual)
            return "attachment project name changed: '" + toUtf8(project) + "'";
    }

    if (auto error = bindMountedVolume(pending->second, directory.get()); !error.empty())
        return error;
    if (!pending->first.volume.empty()) {
        const auto parent = pending->first.target.parent_path();
        const Descriptor waiverDirectory(::open(parent.c_str(), O_SEARCH | O_CLOEXEC));
        if (waiverDirectory.get() < 0)
            return systemError("cannot open waiver directory during attachment recovery", parent);
        if (auto error = bindMountedVolume(pending->first, waiverDirectory.get()); !error.empty())
            return error;
    }

    const auto projectState = inspect(destination, false);
    if (!projectState)
        return systemError("cannot inspect project during attachment recovery", project);
    if (*projectState == pending->second.before) {
        const auto waiverState = inspect(pending->first.target, true);
        if (!waiverState)
            return systemError("cannot inspect waiver during attachment recovery", pending->first.target);
        if (waiverState->sameData(pending->first.after)) {
            const auto staged = inspect(pending->second.stage, true);
            if (!staged || *staged != pending->second.after)
                return "staged project changed: '" + toUtf8(pending->second.stage) + "'";
            if (inspect(project, false) != projectState ||
                inspect(destination.filename(), false, directory.get()) != projectState ||
                inspect(pending->second.stage.filename(), true, directory.get()) != staged ||
                inspect(pending->first.target, true) != waiverState)
                return "attachment files changed during recovery";
            if (::renameat(directory.get(), pending->second.stage.filename().c_str(),
                           directory.get(), destination.filename().c_str()) != 0)
                return systemError("cannot publish recovered project", project);
        }
        else if (!waiverState->sameData(pending->first.before)) {
            return "waiver file changed during interrupted attachment: '" + toUtf8(pending->first.target) + "'";
        }
    }
    else if (!projectState->sameData(pending->second.after)) {
        return "project file changed during interrupted attachment: '" + toUtf8(project) + "'";
    }

    if (auto error = removeStage(pending->first.stage, pending->first.after, pending->first.before); !error.empty())
        return error;
    if (auto error = removeStage(pending->firstBackup, pending->first.before); !error.empty())
        return error;
    if (auto error = removeStage(pending->second.stage, pending->second.after); !error.empty())
        return error;
    if (inspect(journal, true) != stored->identity)
        return "attachment journal changed during recovery: '" + toUtf8(journal) + "'";
    if (::unlinkat(directory.get(), journal.filename().c_str(), 0) != 0)
        return systemError("cannot remove attachment journal", journal);
    return {};
}

fs::path reportJournalPath(const fs::path& directory) {
    return directory / ".opencdc-csv-publication-v1";
}

std::optional<std::string> encodePendingReports(std::span<const PendingReport> reports,
                                                const fs::path& directory, int directoryFd) {
    struct stat state {};
    if (::fstat(directoryFd, &state) != 0)
        return std::nullopt;
    std::ostringstream out;
    out << kReportHeader << '\n' << std::quoted(toUtf8(directory)) << '\n'
        << static_cast<std::uint64_t>(state.st_dev) << ' ' << static_cast<std::uint64_t>(state.st_ino) << ' '
        << std::quoted(volumeUuid(directoryFd)) << '\n';
    for (const auto& report : reports) {
        encodeUpdate(out, report.update);
        out << std::quoted(toUtf8(report.backup)) << '\n';
    }
    return std::move(out).str();
}

namespace {

struct InterruptedReport {
    PendingReport report;
    FileStamp target;
    FileStamp stage;
    FileStamp backup;
};

fs::path relocatedReportPath(const fs::path& path, const fs::path& original, const fs::path& directory) {
    if (original == directory)
        return path;
    const auto relative = path.lexically_relative(original);
    if (relative.empty() || *relative.begin() == "..")
        return path;
    return directory / relative;
}

std::string inspectReport(InterruptedReport& entry, int directory) {
    auto& update = entry.report.update;
    if (auto error = bindMountedVolume(update, directory, "CSV publication"); !error.empty())
        return error;
    for (const auto& [path, stamp] : {std::pair{&update.target, &entry.target},
                                    std::pair{&update.stage, &entry.stage},
                                    std::pair{&entry.report.backup, &entry.backup}}) {
        const auto state = inspect(path->filename(), true, directory);
        if (!state)
            return systemError("cannot inspect interrupted CSV file", *path);
        *stamp = *state;
        if (stamp->inode != 0 && !stamp->sameData(update.before) &&
            (stamp == &entry.backup || !stamp->sameData(update.after)))
            return "interrupted CSV file changed: '" + toUtf8(*path) + "'";
    }
    if (!entry.target.sameData(update.before) && !entry.target.sameData(update.after))
        return "interrupted CSV target changed: '" + toUtf8(update.target) + "'";
    return {};
}

std::string restoreReport(const InterruptedReport& entry) {
    const auto& [update, backup] = entry.report;
    if (!entry.target.sameData(update.after))
        return {};
    const Descriptor directory(::open(update.target.parent_path().c_str(), O_SEARCH | O_NOFOLLOW | O_CLOEXEC));
    const auto name = update.target.filename();
    if (directory.get() < 0)
        return systemError("cannot open interrupted CSV directory", update.target.parent_path());
    if (inspect(name, true, directory.get()) != entry.target)
        return "CSV target changed during recovery: '" + toUtf8(update.target) + "'";
    if (update.before.inode == 0) {
        if (::unlinkat(directory.get(), name.c_str(), 0) != 0)
            return systemError("cannot remove partially published CSV file", update.target);
        return {};
    }
    const bool swapped = entry.stage.sameData(update.before);
    const auto source = (swapped ? update.stage : backup).filename();
    if (inspect(source, true, directory.get()) != (swapped ? entry.stage : entry.backup))
        return "CSV backup changed during recovery: '" + toUtf8(update.target) + "'";
    if (::renameat(directory.get(), source.c_str(), directory.get(), name.c_str()) != 0)
        return systemError("cannot restore interrupted CSV file", update.target);
    return {};
}

} // namespace

Result<ReportRecovery> recoverPendingReports(const fs::path& journal, std::span<const fs::path> targets) {
    const auto failure = [](std::string message) -> Result<ReportRecovery> {
        return Diagnostic{"CSV-RECOVER", Severity::Error, std::move(message), {}, {}};
    };
    const auto directoryPath = journal.parent_path();
    const Descriptor root(::open(directoryPath.c_str(), O_SEARCH | O_NOFOLLOW | O_CLOEXEC));
    if (root.get() < 0)
        return failure(systemError("cannot open CSV publication directory", directoryPath));
    const auto journalName = journal.filename();
    const Descriptor record(::openat(root.get(), journalName.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    if (record.get() < 0) {
        if (errno == ENOENT)
            return ReportRecovery::NoPendingExport;
        return failure(systemError("cannot read CSV publication journal", journal));
    }
    std::string readError;
    auto data = readJournal(record.get(), journal, "CSV publication", readError);
    if (!data)
        return failure(std::move(readError));

    std::istringstream in(std::move(data->text));
    std::string header;
    std::getline(in, header);
    const auto invalid = failure("invalid or mismatched CSV publication journal: '" + toUtf8(journal) + "'");
    auto originalDirectory = directoryPath;
    if (header == kReportHeader) {
        std::string originalPath, volume;
        std::uint64_t device = 0, inode = 0;
        if (!(in >> std::quoted(originalPath) >> device >> inode >> std::quoted(volume)) || inode == 0 ||
            !validVolumeUuid(volume))
            return invalid;
        originalDirectory = fromUtf8(originalPath);
        if (!originalDirectory.is_absolute() ||
            (originalDirectory != originalDirectory.root_path() && !cleanAbsolutePath(originalDirectory)))
            return invalid;
        struct stat state {};
        if (::fstat(root.get(), &state) != 0)
            return failure(systemError("cannot inspect CSV publication directory", directoryPath));
        if (static_cast<std::uint64_t>(state.st_ino) != inode ||
            (volume.empty() ? static_cast<std::uint64_t>(state.st_dev) != device : volumeUuid(root.get()) != volume))
            return failure("CSV output directory has changed: '" + toUtf8(directoryPath) + "'");
    } else if (header != kLegacyReportHeader) {
        return invalid;
    }
    std::set<fs::path> names(targets.begin(), targets.end());
    if (names.size() != targets.size() || !names.insert(journal).second)
        return invalid;
    std::vector<InterruptedReport> entries;
    entries.reserve(targets.size());
    for (const auto& target : targets) {
        InterruptedReport entry{};
        auto& [update, backup] = entry.report;
        std::string backupName;
        if (!decodeUpdate(in, update, false) || !(in >> std::quoted(backupName)))
            return invalid;
        backup = fromUtf8(backupName);
        if (!cleanAbsolutePath(update.target) || update.after.inode == 0 || update.after.inode == update.before.inode ||
            !privateStage(update.stage, update.target) || !privateStage(backup, update.target) ||
            relocatedReportPath(update.target, originalDirectory, directoryPath) != target)
            return invalid;
        update.target = target;
        update.stage = target.parent_path() / update.stage.filename();
        backup = target.parent_path() / backup.filename();
        if (!names.insert(update.stage).second || !names.insert(backup).second)
            return invalid;
        const Descriptor directory(::open(target.parent_path().c_str(), O_SEARCH | O_NOFOLLOW | O_CLOEXEC));
        if (directory.get() < 0)
            return failure(systemError("cannot open interrupted CSV directory", target.parent_path()));
        if (auto error = inspectReport(entry, directory.get()); !error.empty())
            return failure(std::move(error));
        entries.push_back(std::move(entry));
    }
    in >> std::ws;
    if (!in.eof() || inspect(journalName, true, root.get()) != data->identity)
        return invalid;

    const bool complete = std::ranges::all_of(entries, [](const auto& entry) {
        return entry.target.sameData(entry.report.update.after);
    });
    if (!complete) {
        for (const auto& entry : entries) {
            const auto& update = entry.report.update;
            if (entry.target.sameData(update.after) && update.before.inode != 0 &&
                !entry.stage.sameData(update.before) && !entry.backup.sameData(update.before))
                return failure("previous CSV file missing during recovery: '" + toUtf8(update.target) + "'");
        }
        for (auto it = entries.rbegin(); it != entries.rend(); ++it)
            if (auto error = restoreReport(*it); !error.empty())
                return failure(std::move(error));
    }
    for (const auto& entry : entries) {
        const auto& [update, backup] = entry.report;
        const Descriptor directory(::open(update.target.parent_path().c_str(), O_SEARCH | O_NOFOLLOW | O_CLOEXEC));
        if (directory.get() < 0)
            return failure(systemError("cannot open interrupted CSV directory", update.target.parent_path()));
        const auto state = inspect(update.target.filename(), true, directory.get());
        if (!state || !state->sameData(complete ? update.after : update.before))
            return failure("CSV target changed during recovery: '" + toUtf8(update.target) + "'");
        if (auto error = removeStage(update.stage, update.after, update.before, directory.get()); !error.empty())
            return failure(std::move(error));
        if (auto error = removeStage(backup, update.before, {}, directory.get()); !error.empty())
            return failure(std::move(error));
    }
    if (inspect(journalName, true, root.get()) != data->identity)
        return failure("CSV publication journal changed during recovery: '" + toUtf8(journal) + "'");
    if (::unlinkat(root.get(), journalName.c_str(), 0) != 0)
        return failure(systemError("cannot remove CSV publication journal", journal));
    return complete ? ReportRecovery::KeptPublished : ReportRecovery::RestoredPrevious;
}

} // namespace opencdc::detail
