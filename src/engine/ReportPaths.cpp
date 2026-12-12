#include "engine/ReportPaths.h"

#include "core/PathUtil.h"
#include "engine/AnalysisSession.h"

#include <algorithm>
#include <map>
#include <span>

#if defined(__APPLE__)
#    include <cerrno>
#    include <fcntl.h>
#    include <sys/stat.h>
#    include <unistd.h>
#endif

namespace opencdc::engine {

namespace {

namespace fs = std::filesystem;

std::filesystem::path resolvedReportPath(const std::filesystem::path& file) {
    if (pathContainsNul(file))
        return file;
    std::error_code ec;
    auto candidate = fs::absolute(file, ec);
    if (ec)
        return file.lexically_normal();
    std::vector<fs::path> followed;
    for (;;) {
        const auto path = fs::weakly_canonical(candidate, ec);
        if (ec)
            return candidate.lexically_normal();
        // weakly_canonical can leave a dangling final link unresolved.
        const auto target = fs::read_symlink(path, ec);
        if (ec || std::ranges::find(followed, path) != followed.end())
            return path;
        followed.push_back(path);
        candidate = path.parent_path() / target;
    }
}

struct ReportPath {
    fs::path original;
    fs::path key;
};

#if defined(__APPLE__)
fs::path existingDirectoryForNewPath(const fs::path& path) {
    std::error_code ec;
    if (fs::exists(path, ec) || ec)
        return {};
    for (auto dir = path.parent_path(); !dir.empty(); dir = dir.parent_path()) {
        if (fs::exists(dir, ec))
            return fs::is_directory(dir, ec) ? dir : fs::path{};
        if (ec || !dir.has_relative_path())
            break;
    }
    return {};
}

// Probe names in a private directory on the destination volume. A filesystem
// can apply both case folding and Unicode equivalence before a file exists.
// Directory descriptors keep long destination prefixes out of marker paths.
class NameProbe {
public:
    explicit NameProbe(const fs::path& directory) {
        parent_ = ::open(directory.c_str(), O_SEARCH | O_CLOEXEC);
        if (parent_ == -1)
            return;
        for (int attempt = 0; attempt < 16; ++attempt) {
            auto name = ".opencdc-names-" + uniqueToken();
            if (::mkdirat(parent_, name.c_str(), 0700) == 0) {
                directory_ = std::move(name);
                probe_ = ::openat(parent_, directory_.c_str(), O_SEARCH | O_NOFOLLOW | O_CLOEXEC);
                return;
            }
            if (errno != EEXIST)
                return;
        }
    }

    NameProbe(const NameProbe&) = delete;
    NameProbe& operator=(const NameProbe&) = delete;

    ~NameProbe() {
        if (probe_ != -1) {
            for (const auto& marker : markers_)
                ::unlinkat(probe_, marker.c_str(), AT_REMOVEDIR);
            ::close(probe_);
        }
        if (!directory_.empty())
            ::unlinkat(parent_, directory_.c_str(), AT_REMOVEDIR);
        if (parent_ != -1)
            ::close(parent_);
    }

    [[nodiscard]] bool isOpen() const { return probe_ != -1; }

    [[nodiscard]] const fs::path* representative(const fs::path& component) {
        if (const auto it = spellings_.find(component); it != spellings_.end())
            return it->second;
        if (::mkdirat(probe_, component.c_str(), 0700) == 0)
            markers_.push_back(component);
        else if (errno != EEXIST)
            return nullptr;
        struct stat identity {};
        if (::fstatat(probe_, component.c_str(), &identity, AT_SYMLINK_NOFOLLOW) != 0)
            return nullptr;
        const auto* spelling = &names_.try_emplace(identity.st_ino, component).first->second;
        spellings_.emplace(component, spelling);
        return spelling;
    }

private:
    int parent_ = -1;
    int probe_ = -1;
    std::string directory_;
    std::vector<fs::path> markers_;
    std::map<ino_t, fs::path> names_;
    std::map<fs::path, const fs::path*> spellings_;
};

std::optional<std::string> matchNewNames(std::vector<ReportPath>& files, std::vector<ReportPath>& directories,
                                         std::vector<ReportPath>& inputs) {
    std::map<fs::path, std::vector<fs::path*>> groups;
    for (auto* outputs : {&files, &directories}) {
        for (auto& path : *outputs) {
            auto directory = existingDirectoryForNewPath(path.key);
            if (!directory.empty())
                groups[std::move(directory)].push_back(&path.key);
        }
    }
    if (groups.empty())
        return std::nullopt;
    for (auto& path : inputs) {
        const auto it = groups.find(existingDirectoryForNewPath(path.key));
        if (it != groups.end())
            it->second.push_back(&path.key);
    }
    for (auto& [directory, paths] : groups) {
        if (paths.size() < 2)
            continue;
        NameProbe probe(directory);
        if (!probe.isOpen()) {
            const auto error = std::error_code(errno, std::generic_category());
            return "cannot check destination names in '" + toUtf8(directory) + "': " + error.message();
        }
        for (auto* path : paths) {
            auto key = directory;
            for (const auto& component : path->lexically_relative(directory)) {
                if (component.empty())
                    continue;
                const auto* name = probe.representative(component);
                if (!name) {
                    const auto error = std::error_code(errno, std::generic_category());
                    return "cannot check destination name '" + toUtf8(*path) + "': " + error.message();
                }
                key /= *name;
            }
            *path = std::move(key);
        }
    }
    return std::nullopt;
}
#endif

void addInput(std::vector<ReportPath>& inputs, const fs::path& path) {
    if (!path.empty())
        inputs.push_back({path, resolvedReportPath(path)});
}

fs::path manifestTarget(const ProjectConfig& project) {
    const auto& revision = project.manifestRevision;
    return revision && revision->entry == project.projectFile ? revision->target : fs::path{};
}

void addRelatedInputs(std::vector<ReportPath>& inputs, const ProjectConfig& project, const AnalysisResult* analysis) {
    addInput(inputs, project.importedFrom);
    if (analysis)
        for (const auto& path : analysis->frontendInputs)
            addInput(inputs, path);
    for (const auto* paths : {&project.sources, &project.verilogLibraryFiles, &project.constraints, &project.waivers,
                             &project.configurationInputs,
                             &project.vivadoClockReports, &project.vivadoIpClockConfigs,
                             analysis && analysis->elaboration ? &analysis->elaboration->parsedFiles : nullptr,
                             analysis && analysis->constraints ? &analysis->constraints->files : nullptr}) {
        if (paths)
            for (const auto& path : *paths)
                addInput(inputs, path);
    }
}

std::optional<std::string> checkOutputPaths(std::span<const fs::path> files, std::span<const fs::path> directories,
                                           std::vector<ReportPath>& inputs, std::string_view outputLabel) {
    if (std::ranges::any_of(files, pathContainsNul) || std::ranges::any_of(directories, pathContainsNul))
        return std::string(outputLabel) + " path contains NUL";
    for (const auto& input : inputs)
        if (pathContainsNul(input.original))
            return "input path contains NUL; cannot verify output protection";
    std::vector<ReportPath> reportFiles;
    reportFiles.reserve(files.size());
    for (const auto& path : files)
        reportFiles.push_back({path, resolvedReportPath(path)});
    std::vector<ReportPath> reportDirectories;
    for (const auto& path : directories)
        reportDirectories.push_back({path, resolvedReportPath(path)});

#if defined(__APPLE__)
    if (const auto error = matchNewNames(reportFiles, reportDirectories, inputs))
        return error;
#endif

    std::map<fs::path, fs::path> outputs;
    std::vector<fs::path> hardLinkedOutputs;
    // A canonical path resolves symlinks, but different hard links retain different names.
    const auto existingOutput = [&](const fs::path& path) -> const fs::path* {
        if (const auto it = outputs.find(path); it != outputs.end())
            return &it->second;
        std::error_code ec;
        const auto links = fs::hard_link_count(path, ec);
        if (!ec && links > 1) {
            for (const auto& output : hardLinkedOutputs)
                if (fs::equivalent(path, output, ec) && !ec)
                    return &outputs.at(output);
        }
        return nullptr;
    };
    for (const auto& [file, path] : reportFiles) {
        if (const auto* other = existingOutput(path))
            return "report output '" + toUtf8(file) + "' conflicts with report output '" + toUtf8(*other) + "'";
        outputs.emplace(path, file);
        std::error_code ec;
        const auto links = fs::hard_link_count(path, ec);
        if (!ec && links > 1)
            hardLinkedOutputs.push_back(path);
    }
    const auto conflictingOutput = [&](fs::path dir) -> const fs::path* {
        while (dir.has_relative_path()) {
            if (const auto it = outputs.find(dir); it != outputs.end())
                return &it->second;
            dir = dir.parent_path();
        }
        return nullptr;
    };
    for (const auto& output : outputs)
        if (const auto* file = conflictingOutput(output.first.parent_path()))
            return "report output '" + toUtf8(*file) + "' conflicts with a report directory";
    for (const auto& dir : reportDirectories)
        if (const auto* file = conflictingOutput(dir.key))
            return "report output '" + toUtf8(*file) + "' conflicts with a report directory";

    for (const auto& [input, path] : inputs) {
        if (const auto* output = existingOutput(path))
            return std::string(outputLabel) + " '" + toUtf8(*output) + "' would overwrite project input '" +
                   toUtf8(input) + "'";
    }
    return std::nullopt;
}

} // namespace

ReportProjectPaths reportProjectPaths(const ProjectConfig& project) {
    return {project.projectFile, manifestTarget(project), project.configurationInputs};
}

std::optional<std::string> reportPathError(const AnalysisResult& result, const ReportProjectPaths& activeProject,
                                          const std::vector<std::filesystem::path>& files,
                                          const std::vector<std::filesystem::path>& directories) {
    if (std::ranges::any_of(files, pathContainsNul) || std::ranges::any_of(directories, pathContainsNul))
        return "report output path contains NUL";
    if (files.empty())
        return std::nullopt;
    std::vector<ReportPath> inputs;
    addInput(inputs, activeProject.entry);
    addInput(inputs, result.project.projectFile);
    addInput(inputs, activeProject.target);
    addInput(inputs, manifestTarget(result.project));
    for (const auto& input : activeProject.configurationInputs)
        addInput(inputs, input);
    addRelatedInputs(inputs, result.project, &result);
    return checkOutputPaths(files, directories, inputs, "report output");
}

#if defined(__APPLE__)
std::optional<std::string> projectSavePathError(const std::filesystem::path& target, const ProjectConfig& draft,
                                              const ProjectConfig* active, const AnalysisResult* analysis) {
    if (pathContainsNul(target))
        return "project save path contains NUL";
    std::vector<ReportPath> inputs;
    addRelatedInputs(inputs, draft, nullptr);
    if (active && active != &draft)
        addRelatedInputs(inputs, *active, nullptr);
    if (analysis)
        addRelatedInputs(inputs, analysis->project, analysis);
    return checkOutputPaths(std::span{&target, 1}, {}, inputs, "project save");
}
#endif

} // namespace opencdc::engine
