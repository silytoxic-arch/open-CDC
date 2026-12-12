#pragma once

// Verilog file lists (.f): the format of simulators and of many open-source
// IP libraries (Alex Forencich's taxi: taxi_eth_mac_1g_rgmii_fifo.f).
// Paths are relative to the list's directory and can be enclosed in double quotes:
//   file.sv           a source (a nested .f is read in its place)
//   -f other.f        a nested list (also -F)
//   -v cells.v        a separate Verilog library compilation unit
//   -y cells          a directory searched for referenced Verilog definitions
//   +libext+.v+.sv    suffixes to try, in order (defaults: .v, .sv)
//   +incdir+dir       an include directory (several separated by '+')
//   +define+A=1+B     macros
//   -Idir or -I dir    include directory
//   -DNAME=value or -D NAME=value    macro definition
// Missing include paths and macro names are errors, including empty quoted operands.
// A macro may have no value (FLAG) or an empty value (EMPTY=).
// Comments (// and #, outside double quotes) and blank lines are skipped.
// Other options are reported as ignored.

#include "core/Diagnostic.h"
#include "core/SourceLocation.h"
#include "frontend/Frontend.h"

#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace opencdc::engine {

inline constexpr auto kFileListCode = "PRJ-FILELIST";
inline constexpr auto kIgnoredFileListOptionCode = "PRJ-FILELIST-OPTION";

[[nodiscard]] inline bool isFileListDiagnostic(const Diagnostic& diagnostic) noexcept {
    return diagnostic.code == kFileListCode || diagnostic.code == kIgnoredFileListOptionCode;
}

struct IgnoredFileListOption {
    std::string text;
    SourceLocation location;
};

/// Optional desktop reader for a native manifest and its nested file lists.
/// Called synchronously on the loading worker, never retained by the project.
struct ProjectInputReader {
    std::function<Result<std::string>(const std::filesystem::path&)> read;
    /// May throw OperationCancelled at the caller's cancellation boundary.
    std::function<void()> checkCancellation = {};
    void checkpoint() const {
        if (checkCancellation)
            checkCancellation();
    }
};

struct FileListResult {
    std::vector<std::filesystem::path> sources;
    std::vector<std::filesystem::path> verilogLibraryFiles;
    frontend::VerilogLibrarySearch verilogLibrarySearch;
    /// File lists opened, including nested lists. macOS also retains aliases used to reach them.
    std::vector<std::filesystem::path> lists;
    std::vector<std::filesystem::path> includeDirs;
    std::vector<frontend::MacroDefine> defines;
    std::vector<IgnoredFileListOption> ignored; ///< options that were not evaluated
    std::string error;                ///< an unreadable list or a malformed entry (empty: none)
    SourceLocation errorLocation;
};

/// A file list path (.f, any case).
[[nodiscard]] bool isFileList(const std::filesystem::path& file);

/// The sources of `list` and of the lists it names. Files already in `seen`
/// (canonical paths: a library listed by several lists) are skipped; the
/// sources returned are added to it after the list is read successfully.
[[nodiscard]] FileListResult readFileList(const std::filesystem::path& list, std::set<std::filesystem::path>& seen,
                                          const ProjectInputReader* reader = nullptr);

} // namespace opencdc::engine
