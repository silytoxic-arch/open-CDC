#pragma once

#include "clock/ClockModel.h"
#include "constraints/Sdc.h"
#include "core/Diagnostic.h"
#include "graph/DesignView.h"

#include <memory>

namespace opencdc::clock {

/// Clock analysis (stage 3):
///  1. constraint clocks (create_clock / create_generated_clock) are attached
///     to their source bits;
///  2. every register clock pin is traced backwards through aliases, ports,
///     inverters, clock gating and clock multiplexers to its source(s):
///     a constrained net, a top-level input (primary clock), a register
///     output (divider clock) or an unresolved instance (black-box clock);
///  3. the relation of every clock pair is derived: same, synchronous
///     (common source), asynchronous/exclusive (set_clock_groups) or unknown.
///     Different clock names alone never imply "asynchronous".
///
/// Diagnostics: CLK-UNRESOLVED, CLK-CONSTANT, CLK-GATED, CLK-MUX,
/// CLK-RELATION-UNKNOWN, CLK-UNUSED, CLK-LATCHES, CON-UNMATCHED.
/// Throws OperationCancelled when the cancellation token is set.
[[nodiscard]] std::shared_ptr<const ClockModel> analyzeClocks(const graph::DesignView& view,
                                                              const constraints::ConstraintSet& constraints,
                                                              DiagnosticSink& sink,
                                                              const CancellationToken& cancel = {});

/// Resolve active timing slots per I/O delay declaration after replacements.
[[nodiscard]] std::vector<std::vector<constraints::PortDelayTarget>> effectivePortDelayTargets(
    const graph::DesignView& view, const constraints::ConstraintSet& constraints, const ClockModel& clocks,
    bool input, const CancellationToken& cancel);

/// Resolve clock identities for Tcl from the declarations already read.
[[nodiscard]] constraints::TclClockBindings traceTclClockBindings(const graph::DesignView& view,
                                                                 const constraints::ConstraintSet& constraints,
                                                                 const CancellationToken& cancel);

/// Check concrete Tcl clock property reads that preceded later clock declarations.
[[nodiscard]] std::set<constraints::TclClockRead> invalidatedTclClockReads(
    const graph::DesignView& view, const constraints::ConstraintSet& constraints, const CancellationToken& cancel,
    constraints::TclReplayScopes* discardedScopes = nullptr, bool keepRelationScopes = false);

/// Validate timing queried while the constraint interpreter is still building
/// the set of clock declarations. Both indices refer to that current set.
[[nodiscard]] bool generatedClockHasUnverifiedControl(const graph::DesignView& view,
                                                   const constraints::ConstraintSet& constraints,
                                                   std::size_t definition, std::size_t master,
                                                   const CancellationToken& cancel);

} // namespace opencdc::clock
