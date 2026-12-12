#pragma once
// Internal interface between the language frontends for mixed-language
// designs (not part of the public frontend API).

#include "frontend/Frontend.h"

#include <functional>
#include <map>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace opencdc::frontend::detail {

/// Note attached to "unknown module" errors.
inline constexpr const char* kUnknownModuleHint =
    "if it is a vendor IP core: add its Vivado configuration <ip>.xci to the sources (FIFO Generator, "
    "AXI4-Stream Data FIFO, Clocking Wizard, Block Memory Generator, CORDIC and other one-clock datapath IP, "
    "the DDR2/DDR3 memory interface, XADC Wizard, AXI GPIO/IIC/Timer/UART/Quad SPI, Slice/Concat/Constant, ILA and VIO are "
    "modelled from it), or the HDL the IP generates (Vivado: "
    "<ip>/synth/<ip>.v or .vhd, or its simulation netlist; Quartus: the megafunction's .v/.vhd), or set the "
    "project option 'unknownModules' to 'blackbox' to analyze the rest of the design around it";

struct VhdlPortDeclaration {
    std::string name;
    ir::PortDir direction;
    bool hasInputDefault;
};
using VhdlPortDeclarations = std::map<std::string, std::vector<VhdlPortDeclaration>, std::less<>>;
using VhdlInputWidthResolver = std::function<std::vector<std::uint32_t>(const ir::ChildInstance&)>;

/// Adds the assignment that widens an output in its parent and returns
/// the target for the child binding.
[[nodiscard]] inline ir::SigSpec bindOutputExtension(ir::ModuleBody& parent, const ir::SigSpec& actual,
                                                     std::uint32_t width, bool signExtend,
                                                     const SourceLocation& origin) {
    const auto actualWidth = actual.width();
    if (width == 0 || actualWidth <= width)
        return actual;
    if (signExtend) {
        // A resolved parent net can have other drivers on its low bits.
        // Extend the child's own value before it participates in resolution.
        const auto net = parent.addTemp("output", width);
        parent.net(net).loc = origin;
        const auto value = parent.netSig(net);
        parent.connections.push_back({actual, value.resized(actualWidth, true), ir::ConnKind::Assign, origin});
        return value;
    }
    const auto padding = actualWidth - width;
    parent.connections.push_back({actual.extract(width, padding), ir::SigSpec::constant(0, padding),
                                  ir::ConnKind::Assign, origin});
    return actual.extract(0, width);
}

struct VerilogMixedOptions {
    /// Definitions provided by the other language: instances of them are kept
    /// as unresolved children (parameters and port actuals as written).
    std::set<std::string> foreignModules;
    const VhdlPortDeclarations* vhdlPorts = nullptr;
    VhdlInputWidthResolver vhdlInputWidths;
    /// Top modules; empty: inferred by slang.
    std::vector<std::string> tops;
    /// Unbound VHDL units to look for in Verilog library directories.
    std::span<const std::string> libraryLookups;
    /// Output: non-local parameter names of every module definition.
    std::map<std::string, std::vector<std::string>>* moduleParams = nullptr;
    /// Built-in vendor primitive models: connections to ports they do not
    /// model are reported as information (FE-PRIMITIVE-PORT), not errors.
    std::set<std::string> lenientModules;
    /// Unknown modules are black boxes (warning FE-BLACKBOX-MODULE), not errors.
    bool blackBoxUnknown = false;
};

/// The slang frontend with mixed-language options.
[[nodiscard]] Result<FrontendOutput> elaborateVerilog(const FrontendInput& input, DiagnosticSink& sink,
                                                      const VerilogMixedOptions* mixed);

} // namespace opencdc::frontend::detail
