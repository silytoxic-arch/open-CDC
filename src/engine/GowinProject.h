#pragma once

// Gowin EDA projects (.gprj) as OpenCDC projects.
//
// A .gprj (XML) names the device and lists the project's files, each with a
// type and an enable flag:
//   <File path="src/top.v" type="file.verilog" enable="1"/>
// The synthesis settings are in a JSON file of the project's impl directory:
// impl/<project>_process_config.json (newer Gowin EDA) or
// impl/project_process_config.json. The import takes:
// - the enabled design files: file.verilog (.v, .sv, .vo), file.vhdl;
// - the timing constraints: file.sdc;
// - from the settings: the top module (TopModule; empty: found by OpenCDC),
//   the Verilog standard (Verilog_Standard: Vlg_Std_V1995, Vlg_Std_V2001,
//   Vlg_Std_2001, Vlg_Std_Sysv2017) and the include directories (IncludePath).
// Missing enabled design and SDC files are reported and kept in the project
// configuration. Physical constraints, analyzer configurations and other
// unsupported file types are reported separately (PRJ-GPRJ-*).

#include "core/Result.h"
#include "engine/ProjectConfig.h"

#include <filesystem>
#include <span>
#include <string_view>

namespace opencdc::engine {

/// A .gprj.
[[nodiscard]] bool isGowinProjectFile(const std::filesystem::path& file);

/// The project `file` with the settings of its impl directory.
/// Each selected .vo replaces one enabled Verilog source with the same path
/// stem. Relative selections are resolved against the directory of `file`.
/// Errors: PRJ-OPEN, PRJ-GPRJ-PARSE, PRJ-GPRJ-NETLIST.
[[nodiscard]] Result<ProjectConfig> projectFromGprjFile(const std::filesystem::path& file,
                                                        std::span<const std::filesystem::path> netlists = {});

/// The project text `gprjText` of `gprjFile` and the settings `configJson`
/// (empty: none); paths resolve against the project directory.
[[nodiscard]] Result<ProjectConfig> projectFromGprjText(std::string_view gprjText, std::string_view configJson,
                                                        const std::filesystem::path& gprjFile);

} // namespace opencdc::engine
