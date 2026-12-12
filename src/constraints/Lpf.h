#pragma once

// Lattice preference files (.lpf, Diamond): the timing preferences that matter
// for clock analysis, as SDC commands that the SDC reader interprets.
//
//   FREQUENCY PORT "clk" 25 MHZ;             create_clock on the port
//   FREQUENCY NET "u/clk" 100 MHZ;           create_clock on the net
//   PERIOD PORT|NET "clk" 10 NS;             likewise
//   INPUT_SETUP PORT "din" 4 NS CLKPORT "clk";    set_input_delay
//   CLOCK_TO_OUT PORT "dout" 5 NS CLKNET "clk";   set_output_delay
//   CLOCK_TO_OUT PORT "dout" MAX 5 NS CLKNET "clk" CLKOUT PORT "txc";
//                                            verify the clock at both references
//   BLOCK PATH FROM CLKNET "a" TO CLKNET "b";
//                                            set_false_path between the clocks of the
//                                            nets (or between PORT and CELL endpoints)
//   BLOCK NET "a";                          set_false_path through the selected net
//   BLOCK COMP "u" PIN "D";                 set_false_path through the selected pin
//   DEFINE BUS "b" NET "n0" NET "n1";
//   BLOCK BUS "b";                          set_false_path through any member net
//
// BLOCK INTERCLOCKDOMAIN PATHS requires explicit clock pairs for OpenCDC analysis.
// Other timing preferences (MULTICYCLE, MAXDELAY, ...) are listed in
// one CON-LPF-IGNORED note; physical preferences (LOCATE,
// IOBUF, SYSCONFIG, ...) are skipped silently. BLOCK RESETPATHS, ASYNCPATHS
// and JTAGPATHS exclude paths that CDC analysis does not time either.
// Each SDC command is written on the line of its preference, so diagnostics
// name the preference's line.

#include "core/Diagnostic.h"

#include <string>
#include <string_view>

namespace opencdc::constraints {

inline constexpr char kLpfBusQueryOption[] = "-lpf_bus";
inline constexpr char kLpfBusMemberCode[] = "CON-LPF-BUS";
inline constexpr char kLpfClockOutCode[] = "CON-LPF-CLKOUT";

/// The SDC text for the preferences in `text` of `fileName`.
/// Diagnostics: CON-LPF-IGNORED (info), CON-LPF-PARSE (warning).
[[nodiscard]] std::string lpfToSdc(std::string_view text, const std::string& fileName, DiagnosticSink& sink);

/// A Lattice preference file (.lpf, any case).
[[nodiscard]] bool isLpfFile(std::string_view fileName);

/// A Lattice synthesis constraint file (.ldc, any case).
[[nodiscard]] bool isLdcFile(std::string_view fileName);

} // namespace opencdc::constraints
