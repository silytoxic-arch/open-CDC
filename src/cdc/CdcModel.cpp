#include "cdc/CdcModel.h"

#include <algorithm>
#include <iterator>

namespace opencdc::cdc {

std::string loopEndpointName(const graph::DesignView& view, const LoopCutEndpoint& endpoint) {
    if (const auto* net = std::get_if<ir::NetId>(&endpoint.cellOrNet))
        return view.name({endpoint.instance, *net, *endpoint.outputBit});
    const auto& body = view.bodyOf(endpoint.instance);
    const auto output = body.cells.at(std::get<std::uint32_t>(endpoint.cellOrNet)).output;
    if (endpoint.outputBit)
        return view.name({endpoint.instance, output, *endpoint.outputBit});
    return view.design().instance(endpoint.instance).hierPath + "." + body.net(output).name;
}

const SourceLocation& loopEndpointLocation(const graph::DesignView& view, const LoopCutEndpoint& endpoint) {
    if (const auto* net = std::get_if<ir::NetId>(&endpoint.cellOrNet))
        return view.aliasLocation({endpoint.instance, *net, *endpoint.outputBit});
    return view.bodyOf(endpoint.instance).cells.at(std::get<std::uint32_t>(endpoint.cellOrNet)).origin;
}

std::string_view toString(SourceKind v) noexcept {
    switch (v) {
        case SourceKind::Register: return "register";
        case SourceKind::Latch: return "latch";
        case SourceKind::PrimaryInput: return "input";
        case SourceKind::BlackBox: return "black-box";
    }
    return "?";
}

std::string_view outputConnectionLabel(OutputConnection connection) noexcept {
    switch (connection) {
        case OutputConnection::Direct: return "Direct output";
        case OutputConnection::Inverted: return "Inverted output";
        case OutputConnection::Logic: return "Output via logic";
        case OutputConnection::Unknown: return "Output";
    }
    return "Output";
}

std::string_view toString(Pin v) noexcept {
    switch (v) {
        case Pin::Data: return "data";
        case Pin::Enable: return "enable";
        case Pin::SyncReset: return "sync-reset";
        case Pin::AsyncReset: return "async-reset";
    }
    return "?";
}

std::string_view toString(MissingClock v) noexcept {
    switch (v) {
        case MissingClock::Source: return "source";
        case MissingClock::Destination: return "destination";
        case MissingClock::Both: return "both";
    }
    return "?";
}

std::string_view SkippedConnection::pinName() const noexcept {
    return pin ? toString(*pin) : "value";
}

BlackBoxDriverInfo blackBoxDriverInfo(const graph::DesignView& view, const BlackBoxDriver& driver) {
    const auto& child = view.bodyOf(driver.parent).children.at(driver.child);
    return {view.design().instance(driver.parent).hierPath + "." + child.name,
            child.opaqueDefinition.empty() ? child.definition : child.opaqueDefinition, child.loc};
}

std::string inputBitRangeName(const graph::DesignView& view, const SourceNode& source,
                              std::uint32_t first, std::uint32_t last) {
    const auto& bit = source.first;
    if (first == last)
        return view.name({bit.inst, bit.net, first});
    const auto& net = view.bodyOf(bit.inst).net(bit.net);
    if (net.arrayDepth > 0)
        return view.name({bit.inst, bit.net, first}) + " through " + view.name({bit.inst, bit.net, last});
    return view.design().instance(bit.inst).hierPath + "." + net.name +
           "[" + std::to_string(net.indexOf(last)) + ":" + std::to_string(net.indexOf(first)) + "]";
}

std::string skippedSourceName(const graph::DesignView* view, const SourceNode& source, const SkippedConnection& row) {
    if (!view || !row.inputBits)
        return source.name;
    std::string name;
    for (const auto& [first, last] : row.inputBits->ranges) {
        if (!name.empty())
            name += ", ";
        name += inputBitRangeName(*view, source, first, last);
    }
    if (name.empty())
        name = source.name;
    if (!row.inputBits->complete)
        name += " (input bits incomplete)";
    return name;
}

const clock::RegisterClocking* skippedRegisterCapture(const clock::ClockModel* clocks, SourceKind,
                                                       const SourceNode& destination, const SkippedConnection&) noexcept {
    // The source may be unresolved while the destination's capture clock is known.
    // Keep that evidence for every register dependency, regardless of source kind.
    if (!clocks || destination.kind != SourceKind::Register ||
        destination.index >= clocks->registers.size())
        return nullptr;
    return &clocks->registers[destination.index];
}

std::string skippedCaptureClocks(const clock::ClockModel& clocks, const clock::RegisterClocking& capture) {
    std::string text;
    const auto add = [&](std::string_view item) {
        if (!text.empty())
            text += ", ";
        text += item;
    };
    for (const auto& edge : capture.clocks)
        add(clocks.clock(edge.clock).name + (edge.edge == ir::Edge::Pos ? " (rising)" : " (falling)"));
    const auto qualifiers = skippedCaptureQualifiers(capture);
    if (!qualifiers.empty())
        add(qualifiers);
    return text;
}

std::string skippedCaptureQualifiers(const clock::RegisterClocking& capture) {
    std::string text;
    const auto add = [&](std::string_view item) {
        if (!text.empty())
            text += ", ";
        text += item;
    };
    if (capture.status == clock::ClockStatus::Unresolved)
        add("unresolved clock");
    else if (capture.status == clock::ClockStatus::Constant)
        add("fixed clock level");
    if (capture.gated)
        add("gated");
    if (capture.muxed)
        add("multiplexed");
    return text;
}

std::string skippedClockReason(const clock::ClockModel* clocks, const SourceNode& source,
                                const SourceNode* destination, MissingClock missing) {
    std::string text;
    const auto endpoint = [&](std::string_view label, const SourceNode& node) {
        if (!text.empty())
            text += "\n";
        text += std::string(label) + " clock domain unavailable for " + node.name;
        if (clocks && node.kind == SourceKind::Register && node.index < clocks->registers.size()) {
            const auto& reason = clocks->registers[node.index].reason;
            if (!reason.empty())
                text += ": " + reason;
        }
    };
    if (missing != MissingClock::Destination)
        endpoint("Source", source);
    if (destination && missing != MissingClock::Source)
        endpoint("Destination", *destination);
    return text;
}

std::optional<clock::ClockId> skippedOutputReferenceClock(const clock::ClockModel* clocks,
                                                          const SkippedOutputConnection& output) {
    if (!clocks)
        return std::nullopt;
    const auto& entries = clocks->clocks;
    const auto first = std::ranges::find(entries, output.clock, &clock::Clock::name);
    if (first == entries.end() || std::find_if(std::next(first), entries.end(), [&](const auto& clock) {
            return clock.name == output.clock;
        }) != entries.end())
        return std::nullopt;
    return clock::ClockId{static_cast<std::uint32_t>(first - entries.begin())};
}

std::string_view toString(SyncType v) noexcept {
    switch (v) {
        case SyncType::None: return "none";
        case SyncType::SingleFlop: return "single-flop";
        case SyncType::TwoFlop: return "two-flop";
        case SyncType::ThreeFlop: return "three-flop";
        case SyncType::MultiFlop: return "multi-flop";
        case SyncType::QualifiedData: return "qualified-data";
        case SyncType::Toggle: return "toggle";
        case SyncType::Gray: return "gray";
        case SyncType::Handshake: return "handshake";
        case SyncType::AsyncFifo: return "async-fifo";
        case SyncType::ResetSync: return "reset-sync";
    }
    return "?";
}

std::string_view toString(SyncStatus v) noexcept {
    switch (v) {
        case SyncStatus::NotSynchronized: return "not-synchronized";
        case SyncStatus::StructureRecognized: return "structure-recognized";
        case SyncStatus::NecessaryConditionsVerified: return "necessary-conditions-verified";
        case SyncStatus::ProtocolUnverified: return "protocol-unverified";
    }
    return "?";
}

std::string_view toString(AnalysisStatus v) noexcept {
    switch (v) {
        case AnalysisStatus::Safe: return "safe";
        case AnalysisStatus::NeedsReview: return "needs-review";
        case AnalysisStatus::PotentialRisk: return "potential-risk";
        case AnalysisStatus::Violation: return "violation";
    }
    return "?";
}

std::string_view toString(CrossingClass v) noexcept {
    switch (v) {
        case CrossingClass::SingleBitControl: return "single-bit-control";
        case CrossingClass::SingleBitData: return "single-bit-data";
        case CrossingClass::MultiBitControl: return "multi-bit-control";
        case CrossingClass::MultiBitData: return "multi-bit-data";
    }
    return "?";
}

} // namespace opencdc::cdc
