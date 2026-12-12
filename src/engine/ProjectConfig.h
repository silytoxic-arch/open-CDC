#pragma once

#include "core/Diagnostic.h"
#include "core/Result.h"
#include "frontend/Frontend.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace opencdc {
class DirectoryLock;
}

namespace opencdc::engine {

struct AnalysisResult;
struct ProjectInputReader;

/// What to assume for clock pairs whose relation cannot be determined
/// (independent sources, no constraint). See docs/architecture.md §4.3.
enum class UnknownClockPolicy {
    Report,      ///< analyze as asynchronous and flag every crossing for review (CDC-010)
    AssumeAsync, ///< analyze as asynchronous, no extra review flag
    AssumeSync,  ///< assume synchronization where known topology and constraints permit it
};

[[nodiscard]] std::string_view toString(UnknownClockPolicy p) noexcept;

enum class ConstraintDialect {
    Auto,    ///< infer dialect from the constraint commands and names
    Quartus, ///< plain filter names denote Quartus keeper collections
};

struct AnalysisOptions {
    UnknownClockPolicy unknownClockRelation = UnknownClockPolicy::Report;
    std::uint32_t minSyncStages = 2; ///< flop chains shorter than this are reported by CDC-002
    std::uint32_t reconvergenceDepth = 2; ///< register levels searched after synchronizers (CDC-005)
    /// Instances of modules defined nowhere: errors (false) or black boxes (true)
    bool blackBoxUnknownModules = true;
    /// No top given and several root modules: the root with the deepest hierarchy
    /// is the top (true), or every root is analyzed (false)
    bool deepestRootTop = false;
    /// Gowin cells with generic names (CLKDIV, OSER10, ...) are modelled
    bool gowinPrimitives = false;
    /// Waivers that expire within this many days are reported (WAIVER-EXPIRING); 0 = never
    std::uint32_t waiverExpiryWarningDays = 30;
};

struct ManifestRevision {
    std::filesystem::path entry;
    std::filesystem::path target;
    std::string contents;
};

struct ProjectFileListInputs {
    struct Source {
        std::filesystem::path file;
        std::string library;
        bool fileList = false;
    };
    std::vector<Source> sources;
    std::vector<std::filesystem::path> includeDirs;
    std::vector<frontend::MacroDefine> defines;
};

/// In-memory form of an OpenCDC project file (*.ocdc.json).
///
/// File format (version 1). Relative paths are relative to the project file:
/// {
///   "format":      "opencdc-project",
///   "version":     1,
///   "name":        "my_design",
///   "top":         "top",                       (optional)
///   "language":    "verilog-2001",              (optional; verilog-2001 | verilog-2005 | systemverilog-2017; default verilog-2001, or systemverilog-2017 when a source is .sv/.svh)
///   "verilogFilesSystemVerilog": true,          (optional; with systemverilog-2017: .v files are SystemVerilog too, as
///                                                in Gowin EDA; default false: .v files keep the Verilog-2005 keywords)
///   "sources":     ["rtl/top.v", "rtl/sync.v",
///                   {"file": "rtl/olo_base_cc_bits.vhd", "library": "olo"}],
///                  (.vhd/.vhdl files are VHDL; a source may name its VHDL library, default "work")
///   "includeDirs": ["rtl/include"],             (optional)
///   "defines":     {"WIDTH": "8", "USE_FIFO": null},  (optional; null = define without value)
///   "parameters":  {"DEPTH": 16, "MODE": "\"FAST\""},  (optional; top-level parameter / generic overrides)
///   "constraints": ["constraints/clocks.sdc",   (optional; SDC/XDC subset)
///                   {"file": "olo_base_cc_bits.tcl", "ref": "olo_base_cc_bits"}],
///                  (a file scoped to a module, as Vivado's read_xdc -ref: run in every instance of it)
///   "constraintDialect": "auto",              (optional; auto | quartus)
///   "waivers":     ["waivers.json"],            (optional; see engine/WaiverFile.h)
///   "vivadoIpClockConfigs": ["ip/pcie4.tcl"], (optional; declarative Vivado PCIe IP configurations)
///   "vivadoClockReports": ["impl/clocks.rpt"],  (optional; Vivado report_clocks output, see engine/VivadoClocks.h)
///   "tclSourceDirs": ["syn/quartus"],           (optional; directories searched for relative Tcl `source`
///                                                paths, e.g. the directory Quartus/Vivado runs the scripts from)
///   "ipRepositories": ["../vivado-library"],    (optional; Vivado IP repositories: an IP given as .xci that
///                                                OpenCDC does not model is taken from its component.xml and HDL)
///   "options":     {"unknownClockRelation": "report",   (optional; report | assume_async | assume_sync)
///                   "minSyncStages": 2,                 (optional; 1..8)
///                   "reconvergenceDepth": 2,            (optional; 0..8)
///                   "unknownModules": "blackbox",       (optional; error | blackbox: modules defined
///                                                        nowhere, e.g. IP cores, are black boxes)
///                   "topSelection": "all",              (optional; all | deepest: without "top", every root
///                                                        module is analyzed, or only the root with the deepest
///                                                        hierarchy: Gowin projects without a top module)
///                   "gowinPrimitives": false,           (optional; Gowin cells with generic names, CLKDIV,
///                                                        OSER10, ..., are modelled: Gowin projects)
///                   "waiverExpiryWarningDays": 30}      (optional; 0..3650: warn about waivers that
///                                                        expire this soon, 0 = never)
/// }
/// Unknown fields in the root, source objects and constraint objects are schema errors.
/// The JSON schema is checked before expanding source file lists.
struct ProjectConfig {
    std::filesystem::path projectFile; ///< absolute path of the .ocdc.json, empty if built in memory or imported
    /// The vendor project this configuration was imported from (a Vivado .xpr, a Quartus .qpf/.qsf),
    /// absolute; empty otherwise.
    /// An imported project has no projectFile: it is saved as a new .ocdc.json, never over the vendor project.
    std::filesystem::path importedFrom;
    /// What the import found (PRJ-XPR-*, PRJ-QSF-*), reported with the analysis' diagnostics.
    std::vector<Diagnostic> importNotes;
    /// Files read while loading this configuration. macOS also keeps their entry paths
    /// for output protection after links change. Retained after Save As; omitted from project JSON.
    std::vector<std::filesystem::path> configurationInputs;
    std::string name;
    std::string top;
    frontend::LanguageStd language = frontend::LanguageStd::Verilog2001;
    bool automaticLanguage = false; ///< native manifests without a language infer it from expanded sources
    bool verilogFilesSystemVerilog = false; ///< SystemVerilog keywords in .v files too (systemverilog-2017 only)
    std::vector<std::filesystem::path> sources;     ///< absolute
    std::vector<std::string> sourceLibraries;       ///< VHDL library per source ("" = work), parallel to sources
    std::vector<std::filesystem::path> verilogLibraryFiles; ///< absolute paths from -v entries in file lists
    frontend::VerilogLibrarySearch verilogLibrarySearch; ///< -y and +libext+ entries in file lists
    std::vector<std::filesystem::path> includeDirs; ///< absolute
    std::vector<frontend::MacroDefine> defines;
    /// Declarations before .f expansion, retained for editing and project serialization.
    std::optional<ProjectFileListInputs> fileListInputs;
    /// Top-level parameter (Verilog) / generic (VHDL) overrides, value in HDL syntax.
    std::vector<std::pair<std::string, std::string>> parameters;
    std::vector<std::filesystem::path> constraints; ///< absolute
    /// Scoped constraints (Vivado read_xdc -ref): the module each constraint
    /// file is scoped to ("" = the whole design), parallel to constraints.
    std::vector<std::string> constraintScopes;
    ConstraintDialect constraintDialect = ConstraintDialect::Auto;
    std::vector<std::filesystem::path> waivers;     ///< absolute
    /// Vivado `report_clocks` outputs whose periods are compared with the
    /// clock model (absolute).
    std::vector<std::filesystem::path> vivadoClockReports;
    /// Declarative Vivado PCIe IP configurations used to verify user_clk periods.
    std::vector<std::filesystem::path> vivadoIpClockConfigs;
    /// Directories searched for relative `source` paths in constraint
    /// scripts, after the directory of the sourcing file (absolute).
    std::vector<std::filesystem::path> tclSourceDirs;
    /// IP repositories (Vivado ip_repo_paths): directories searched for the
    /// component.xml of an IP given as .xci that OpenCDC does not model (absolute).
    std::vector<std::filesystem::path> ipRepositories;
    AnalysisOptions options;
    std::shared_ptr<const ManifestRevision> manifestRevision; ///< bytes and target last seen by the editor

    void recordConfigurationInput(const std::filesystem::path& file);
    /// Directory used for paths and defaults in the native manifest.
    [[nodiscard]] std::filesystem::path projectDirectory() const;
    [[nodiscard]] frontend::LanguageStd effectiveLanguage() const;
    [[nodiscard]] frontend::FrontendInput toFrontendInput() const;
    /// HDLs of the sources: "verilog-2001", "vhdl" or "verilog-2001 + vhdl".
    [[nodiscard]] std::string languageSummary() const;
};

inline constexpr const char* kProjectFormatName = "opencdc-project";
inline constexpr int kProjectFormatVersion = 1;

/// A vendor project, which loadProjectFile imports: Vivado (.xpr), Quartus (.qpf, .qsf),
/// Gowin (.gprj), Lattice Diamond (.ldf) or a FuseSoC core (.core).
[[nodiscard]] bool isVendorProjectFile(const std::filesystem::path& file);

/// Reads and validates a project file. Errors carry codes PRJ-*. A vendor
/// project (isVendorProjectFile) is imported (engine/VivadoProject.h, ...);
/// `coreTarget` is the target of a FuseSoC core (empty: synth, else default).
/// `gowinNetlists` selects sibling .vo files in a Gowin project.
/// A writer passes its held directory locks so pending recovery can finish before editing.
[[nodiscard]] Result<ProjectConfig> loadProjectFile(const std::filesystem::path& file,
                                                    const std::string& coreTarget = {},
                                                    std::span<const std::filesystem::path> gowinNetlists = {},
                                                    const DirectoryLock* heldLocks = nullptr,
                                                    const ProjectInputReader* reader = nullptr);

/// Parses project JSON text; `baseDir` resolves relative paths.
[[nodiscard]] Result<ProjectConfig> parseProjectJson(std::string_view jsonText,
                                                     const std::filesystem::path& baseDir,
                                                     const ProjectInputReader* reader = nullptr);

/// Project JSON text (format version 1) for `cfg`. Paths are written relative
/// to `baseDir` when they can be, with '/' separators; parseProjectJson(text,
/// baseDir) gives back the same configuration.
[[nodiscard]] std::string projectToJson(const ProjectConfig& cfg, const std::filesystem::path& baseDir);

/// Resolve file-list inputs in a serialized desktop draft. A project without lists needs no replacement.
[[nodiscard]] Result<std::optional<ProjectConfig>> resolveProjectFileListDraft(
    const ProjectConfig& draft, std::string_view text, const std::filesystem::path& baseDir);

enum class ProjectSaveMode { Replace, Create };

/// Writes `cfg` to `file` (relative paths against the file's directory). The
/// file is replaced only once the new text is completely written. Error code PRJ-WRITE.
[[nodiscard]] std::optional<Diagnostic> saveProjectFile(const ProjectConfig& cfg, const std::filesystem::path& file,
                                                        ProjectSaveMode mode = ProjectSaveMode::Replace);

#if defined(__APPLE__)
/// Desktop save preserving the destination's symbolic link and checking the
/// revision when saving back to the project already open in the editor.
/// Inputs of the draft, active project and analysis are protected.
[[nodiscard]] std::optional<Diagnostic> saveEditedProject(ProjectConfig& cfg, const std::filesystem::path& file,
                                                          const ProjectConfig* active = nullptr,
                                                          const AnalysisResult* analysis = nullptr);
#endif

} // namespace opencdc::engine
