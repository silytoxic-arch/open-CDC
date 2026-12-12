#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace opencdc::engine {
struct AnalysisResult;
struct ProjectConfig;

struct ReportProjectPaths {
    std::filesystem::path entry;
    std::filesystem::path target{}; ///< manifest resolved when opened or saved
    std::vector<std::filesystem::path> configurationInputs{}; ///< other files read by the active project
};

[[nodiscard]] ReportProjectPaths reportProjectPaths(const ProjectConfig& project);

/// Describe the first destination conflict before opening any report file.
/// Protects the active configuration and the inputs recorded by the analysis.
[[nodiscard]] std::optional<std::string>
reportPathError(const AnalysisResult& result, const ReportProjectPaths& activeProject,
                const std::vector<std::filesystem::path>& files,
                const std::vector<std::filesystem::path>& directories = {});

#if defined(__APPLE__)
/// Checks a resolved project-save target against the draft, active project and last analysis inputs.
/// The manifests themselves are eligible destinations for a project save.
[[nodiscard]] std::optional<std::string>
projectSavePathError(const std::filesystem::path& target, const ProjectConfig& draft,
                     const ProjectConfig* active, const AnalysisResult* analysis);
#endif

} // namespace opencdc::engine
