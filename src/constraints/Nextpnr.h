#pragma once

// Clock declarations read from nextpnr constraint files.
//
//   .pcf (iCE40 physical constraints)
//     set_frequency <net> <MHz>            a clock on one physical net
//     set_io, set_location, ...            placement: skipped
//   .py (a script for nextpnr's --pre-pack, as in the CSI-2 receiver's iCEBreaker test)
//     top-level ctx.addClock("<net>", <MHz>)   a clock on one physical net
//     other statements                     skipped, counted in one CON-NEXTPNR-IGNORED note
//
// Net names are Yosys' hierarchical names ("csi_rx_i.dphy_clk"): '.' separates the levels.
// Each declaration carries its original source line.

#include "core/Diagnostic.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace opencdc::constraints {

struct NextpnrClock {
    std::string net;
    double periodNs;
    std::uint32_t line;
};

/// An iCE40 physical constraint file (.pcf, any case).
[[nodiscard]] bool isPcfFile(std::string_view fileName);
/// A nextpnr pre-pack Python script (.py).
[[nodiscard]] bool isNextpnrScript(std::string_view fileName);

/// Read the clock constraints of a .pcf file.
/// Diagnostics: CON-NEXTPNR-PARSE (warning) for a malformed set_frequency.
[[nodiscard]] std::vector<NextpnrClock> pcfClocks(std::string_view text, const std::string& fileName, DiagnosticSink& sink);
/// Read standalone top-level ctx.addClock calls in a pre-pack script.
/// Diagnostics: CON-NEXTPNR-PARSE (warning), CON-NEXTPNR-IGNORED (info).
[[nodiscard]] std::vector<NextpnrClock> nextpnrScriptClocks(
    std::string_view text, const std::string& fileName, DiagnosticSink& sink);

} // namespace opencdc::constraints
