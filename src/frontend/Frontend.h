#pragma once

#include "core/Diagnostic.h"
#include "core/Progress.h"
#include "core/Result.h"
#include "core/SourceLocation.h"
#include "core/TextEncoding.h"
#include "ir/Design.h"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace opencdc::frontend {

/// HDL language standard used to parse the sources.
enum class LanguageStd {
    Verilog2001,        ///< IEEE 1364-2001 keywords (default for FPGA RTL)
    Verilog2005,        ///< IEEE 1364-2005 keywords
    SystemVerilog2017,  ///< IEEE 1800-2017 (parsed, but RTL extraction support comes later)
};

[[nodiscard]] std::string_view toString(LanguageStd lang) noexcept;
[[nodiscard]] std::optional<LanguageStd> parseLanguageStd(std::string_view text) noexcept;

struct MacroDefine {
    std::string name;
    std::optional<std::string> value; ///< `define NAME VALUE; nullopt means `define NAME
};

struct VerilogLibrarySearch {
    std::vector<std::filesystem::path> directories;
    std::vector<std::string> extensions; ///< empty means .v, then .sv

    bool operator==(const VerilogLibrarySearch&) const = default;
};

struct FrontendInput {
    std::vector<std::filesystem::path> sourceFiles; ///< parsed in order as one compilation unit
    std::vector<std::filesystem::path> verilogLibraryFiles; ///< separate units, never selected as implicit tops
    VerilogLibrarySearch verilogLibrarySearch;
    std::vector<std::filesystem::path> includeDirs;
    std::filesystem::path projectDirectory; ///< base for HDL data files
    std::vector<MacroDefine> defines;
    std::string top; ///< empty: let the elaborator infer top-level modules
    LanguageStd language = LanguageStd::Verilog2001;
    /// SystemVerilog projects: .v files take the SystemVerilog keywords too
    /// (Gowin's "SystemVerilog 2017" setting, which applies to every Verilog
    /// file); otherwise a .v file keeps the Verilog-2005 keywords (Vivado).
    bool verilogFilesSystemVerilog = false;
    /// VHDL: logical library of each source file (parallel to sourceFiles;
    /// missing or empty entries mean "work").
    std::vector<std::string> sourceLibraries;
    /// Overrides of top-level Verilog parameters / VHDL generics: (name, value
    /// written in the source language, e.g. "8" or "\"TRUE\"").
    std::vector<std::pair<std::string, std::string>> topParameters;
    /// Instances of modules defined nowhere (e.g. vendor IP cores whose HDL is
    /// not in the sources) are analyzed as black boxes (warning) instead of
    /// being errors.
    bool blackBoxUnknownModules = true;
    /// `top` empty and several root modules: only the root with the deepest
    /// hierarchy (then the most instances) is elaborated (FE-AUTO-TOP), as a
    /// synthesis tool elaborates one top; false: every root is a top.
    bool deepestRootTop = false;
    /// Gowin cells with generic names (CLKDIV, OSER10, ...) are modelled
    /// (a Gowin project); otherwise such modules stay unknown.
    bool gowinPrimitives = false;
    /// Directories searched for the component.xml of IP given as .xci that
    /// OpenCDC does not model (Vivado's ip_repo_paths): the IP's HDL is used.
    std::vector<std::filesystem::path> ipRepositories;

    /// Runtime-only cancellation for the synchronous elaborate() call.
    const CancellationToken* cancellation = nullptr;
    /// Files read during elaborate(), including discarded or failed attempts.
    SourceFileReads* frontendInputs = nullptr;
    void checkpoint() const {
        if (cancellation)
            cancellation->checkpoint();
    }
};

/// A module (or primitive/interface/program) definition found in the sources.
struct DefinitionInfo {
    std::string name;
    std::string kind; ///< "module", "interface", "program", ...
    SourceLocation location;
};

/// One node of the elaborated instance tree.
struct InstanceInfo {
    std::string name;       ///< instance name, e.g. "u_sync" or "u_sync[3]"
    std::string definition; ///< definition name, e.g. "sync_2ff"
    std::string hierPath;   ///< full hierarchical path, e.g. "top.g_bit[0].u_sync"
    SourceLocation location;
    std::vector<InstanceInfo> children;
};

/// What was found and how it elaborates (used for project/hierarchy views).
struct ElaborationSummary {
    std::vector<std::filesystem::path> parsedFiles; ///< sources, searched libraries and resolved `include files
    std::vector<std::filesystem::path> searchedVerilogLibraryFiles;
    std::vector<DefinitionInfo> definitions;        ///< sorted by name
    std::vector<InstanceInfo> topInstances;
    std::size_t instanceCount = 0;                  ///< all instances incl. tops
};

/// Everything the frontend produces.
struct FrontendOutput {
    ElaborationSummary summary;
    /// RTL-level Design IR. Null only if elaboration produced no usable design.
    std::shared_ptr<const ir::Design> design;
};

/// Abstract HDL frontend, implemented by the slang adapter (Verilog) and the
/// VHDL frontend.
class IFrontend {
public:
    IFrontend() = default;
    IFrontend(const IFrontend&) = delete;
    IFrontend& operator=(const IFrontend&) = delete;
    virtual ~IFrontend() = default;

    /// Parses, elaborates and extracts the Design IR. Every frontend
    /// diagnostic (syntax, semantic, IR extraction) is reported to `sink`.
    /// Returns an error only when nothing usable could be produced (e.g. a
    /// source file cannot be read); a design with errors still yields output
    /// so the user can see what was parsed. If the HDL has errors, the IR is
    /// not built (it would be based on an invalid AST) and `design` is null.
    /// A cancelled input may throw OperationCancelled before it returns an output.
    [[nodiscard]] virtual Result<FrontendOutput> elaborate(const FrontendInput& input, DiagnosticSink& sink) = 0;
};

[[nodiscard]] std::unique_ptr<IFrontend> makeSlangFrontend();
/// VHDL-93/2008 frontend (own implementation).
[[nodiscard]] std::unique_ptr<IFrontend> makeVhdlFrontend();
/// Chooses by file extension: VHDL (.vhd/.vhdl), Verilog/SystemVerilog, or both.
[[nodiscard]] std::unique_ptr<IFrontend> makeDefaultFrontend();
/// True for VHDL source files (.vhd, .vhdl, .vho).
[[nodiscard]] bool isVhdlFile(const std::filesystem::path& p);

} // namespace opencdc::frontend
