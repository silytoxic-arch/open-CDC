#include "graph/ConstantEvaluator.h"

#include <bit>
#include <unordered_set>

namespace opencdc::graph {

using namespace opencdc::ir;

ConstantEvaluator::ConstantEvaluator(const DesignView& view, const CancellationToken* cancel,
                                     std::function<bool(const BitRef&)> stop, unsigned dataVisitLimit)
    : view_(view), cancel_(cancel), stop_(std::move(stop)), dataVisitLimit_(dataVisitLimit) {}

bool isBinary(Logic value) {
    return value == Logic::L0 || value == Logic::L1;
}

std::optional<bool> resetActiveAt(const ResetSpec& reset, std::optional<Logic> level) {
    if (!level)
        return std::nullopt;
    if (!isBinary(*level))
        return reset.nonBinaryActive;
    return (*level == Logic::L1) == reset.activeHigh;
}

bool isLogicalOrReduction(CellKind kind) {
    return kind == CellKind::LogicAnd || kind == CellKind::LogicOr || kind == CellKind::LogicNot ||
           kind == CellKind::ReduceAnd || kind == CellKind::ReduceOr || kind == CellKind::ReduceXor;
}

bool isEqualityComparison(CellKind kind) {
    return kind == CellKind::Eq || kind == CellKind::Ne || kind == CellKind::EqWildRight ||
           kind == CellKind::CaseEq || kind == CellKind::CaseZEq || kind == CellKind::CaseXEq;
}

CellKind scalarGateKind(const Cell& cell) {
    // Logical AND and OR have the same truth table as bitwise gates only
    // once each operand is scalar. Wider operands require a reduction.
    if ((cell.kind == CellKind::LogicAnd || cell.kind == CellKind::LogicOr) &&
        cell.inputs.size() == 2 && cell.inputs[0].width() == 1 && cell.inputs[1].width() == 1)
        return cell.kind == CellKind::LogicAnd ? CellKind::And : CellKind::Or;
    return cell.kind;
}

std::optional<Logic> blockingLevel(CellKind kind) {
    if (kind == CellKind::And)
        return Logic::L0;
    if (kind == CellKind::Or)
        return Logic::L1;
    return std::nullopt;
}

Logic gateValue(CellKind kind, Logic a, Logic b) {
    if (const auto level = blockingLevel(kind); level && (a == *level || b == *level))
        return *level;
    if (!isBinary(a) || !isBinary(b))
        return Logic::X;
    if (kind == CellKind::And || kind == CellKind::Or)
        return a; // with no blocking level, both inputs are the same binary value
    return ((a == b) == (kind == CellKind::Xnor)) ? Logic::L1 : Logic::L0;
}

namespace {

struct ForwardedInput {
    std::size_t input;
    std::uint32_t bit;
    bool inverted = false;
};

std::optional<ForwardedInput> forwardedLogicInput(const Cell& cell, std::uint32_t bit, const auto& level) {
    const auto kind = scalarGateKind(cell);
    if (kind == CellKind::Mux) {
        if (const auto select = level(2, 0)) {
            if (!isBinary(*select))
                return std::nullopt;
            return ForwardedInput{*select == Logic::L1 ? 1u : 0u, bit};
        }
        const auto low = level(0, bit);
        const auto high = level(1, bit);
        if (low && high && isBinary(*low) && isBinary(*high) && low != high)
            return ForwardedInput{2, 0, *low == Logic::L1};
        return std::nullopt;
    }
    if (kind != CellKind::And && kind != CellKind::Or && kind != CellKind::Xor && kind != CellKind::Xnor)
        return std::nullopt;
    const auto left = level(0, bit);
    const auto right = level(1, bit);
    if (left.has_value() == right.has_value())
        return std::nullopt;
    const auto fixed = left ? left : right;
    if (!isBinary(*fixed) || blockingLevel(kind) == fixed)
        return std::nullopt;
    return ForwardedInput{left ? 1u : 0u, bit, gateValue(kind, Logic::L0, *fixed) == Logic::L1};
}

struct SelectorBitLevel {
    std::optional<Logic> value;
    bool binaryAddressOnly = false;
};

bool definesInvalidAddress(const Cell& cell) {
    return cell.kind == CellKind::DynSelect ? cell.readPadding().has_value() : cell.ignoreNonBinaryWriteIndex;
}

struct SelectorProof {
    ConstantEvaluator::IndexedSelectorDomain domain;
    std::optional<Logic> nonBinary;
    bool onlyNonBinary = false;
};

SelectorProof proveIndexedSelector(const Cell& cell, const auto& readLevel, const auto& readSource,
                                   const CancellationToken* cancel) {
    if (cell.inputs.size() < 2)
        return {};
    const auto& selector = cell.inputs[1];
    SelectorProof result;
    auto& domain = result.domain;
    auto& bits = domain.bits;
    const bool wideSigned = cell.isSigned && selector.width() > 64;
    constexpr auto sign = std::uint64_t{1} << 63;
    // Beyond bit 63, representable addresses have zero extension for
    // unsigned selectors and sign extension for signed selectors.
    std::optional<bool> extension = cell.isSigned ? std::nullopt : std::optional{false};
    struct Group {
        std::uint64_t members = 0;
        std::uint64_t inverted = 0;
        std::optional<bool> extensionInverted;
    };
    std::unordered_map<BitRef, Group, BitRefHash> groups;
    for (std::uint32_t bit = 0; bit < selector.width(); ++bit) {
        if (cancel && bit % 256 == 0)
            cancel->checkpoint();
        const auto [level, binaryAddressOnly] = readLevel(selector, bit);
        if (!level) {
            const auto source = readSource(selector, bit);
            if (!source) {
                ++domain.freeBits;
                continue;
            }
            const auto& [ref, inverted] = *source;
            const auto [found, inserted] = groups.try_emplace(ref);
            domain.freeBits += inserted;
            auto& group = found->second;
            if (bit >= 64) {
                if (group.extensionInverted && *group.extensionInverted != inverted)
                    bits.impossible = true;
                group.extensionInverted = inverted;
            }
            else {
                const auto flag = std::uint64_t{1} << bit;
                group.members |= flag;
                if (inverted)
                    group.inverted |= flag;
            }
            continue;
        }
        if (!isBinary(*level)) {
            SelectorProof invalid;
            invalid.domain.bits.impossible = definesInvalidAddress(cell);
            invalid.domain.hasNonBinaryEncoding = true;
            invalid.onlyNonBinary = true;
            if (!binaryAddressOnly)
                invalid.nonBinary = level;
            return invalid;
        }
        const bool one = *level == Logic::L1;
        if (bit >= 64 || (bit == 63 && wideSigned)) {
            if (extension && *extension != one)
                bits.impossible = true;
            else
                extension = one;
        }
        if (bit < 64) {
            const auto flag = std::uint64_t{1} << bit;
            bits.mask |= flag;
            if (binaryAddressOnly)
                bits.conditionalMask |= flag;
            if (one)
                bits.value |= flag;
        }
    }

    IndexedSelectorLinks links;
    const auto addLinks = [&](std::uint64_t members, std::uint64_t inverted) {
        const auto leader = std::bit_floor(members);
        const auto followers = members ^ leader;
        if (!followers)
            return;
        // The link polarity is relative to the highest address bit.
        links.groups.push_back({leader, members, inverted ^ ((inverted & leader) ? members : 0)});
        links.followers |= followers;
    };
    const auto fixRepresentableBits = [&](std::uint64_t mask, std::uint64_t value) {
        bits.impossible |= ((bits.value ^ value) & bits.mask & mask) != 0;
        bits.conditionalMask |= mask & ~bits.mask;
        bits.mask |= mask;
        bits.value |= value & mask;
    };
    // Project onto representable addresses while keeping the original
    // number of physical encodings for range and fallback checks.
    if (wideSigned && extension)
        fixRepresentableBits(sign, *extension ? sign : 0);
    auto signMembers = sign;
    std::uint64_t signInverted = 0;
    for (const auto& [_, group] : groups) {
        const bool hasSign = wideSigned && (group.members & sign);
        const bool signPolarity = (group.inverted & sign) != 0;
        const auto extensionPolarity = hasSign ? std::optional(signPolarity) : group.extensionInverted;
        if (!extensionPolarity) {
            addLinks(group.members, group.inverted);
            continue;
        }
        if (hasSign && group.extensionInverted && *group.extensionInverted != signPolarity)
            bits.impossible = true;
        // Each group member carries this polarity relative to the extension.
        const auto inverted = group.inverted ^ (*extensionPolarity ? group.members : 0);
        if (extension) {
            fixRepresentableBits(group.members, inverted ^ (*extension ? group.members : 0));
        }
        else {
            signMembers |= group.members;
            signInverted |= inverted;
        }
    }
    if (wideSigned && !extension)
        addLinks(signMembers, signInverted);
    if (selector.width() > 64)
        domain.hasUnrepresentableEncoding = bits.impossible ||
            domain.freeBits > 64u - static_cast<unsigned>(std::popcount(bits.mask | links.followers));
    if (links.followers)
        bits.links = std::make_shared<const IndexedSelectorLinks>(std::move(links));
    return result;
}

struct EncodedIndex {
    std::optional<std::uint64_t> value;
    bool nonBinary = false;
    bool outOfRange = false;
};

EncodedIndex proveIndex(const SigSpec& index, const auto& readLevel, bool isSigned, bool checkForNonBinary,
                        const CancellationToken* cancel) {
    bool complete = !index.empty();
    bool outOfRange = false;
    std::uint64_t selector = 0;
    for (std::uint32_t bit = 0; bit < index.width(); ++bit) {
        if (cancel && bit % 256 == 0)
            cancel->checkpoint();
        const auto level = readLevel(index, bit);
        if (!level) {
            if (!checkForNonBinary)
                return {};
            complete = false;
        }
        else if (!isBinary(*level))
            return {{}, true};
        else if (complete) {
            const bool one = *level == Logic::L1;
            if (bit >= 64)
                outOfRange |= one != (isSigned && (selector >> 63) != 0);
            else if (one)
                selector |= std::uint64_t{1} << bit;
        }
    }
    return {complete && !outOfRange ? std::optional(selector) : std::nullopt, false, complete && outOfRange};
}

std::optional<IndexedBitSpan> proveIndexedRead(const Cell& cell, const auto& readLevel,
                                               const CancellationToken* cancel, bool knownPadding = false) {
    if (cell.kind != CellKind::DynSelect || cell.inputs.size() != 2)
        return std::nullopt;
    const bool checkNonBinary = knownPadding || cell.usesZeroReadPadding();
    const auto selector = proveIndex(cell.inputs[1], readLevel, cell.isSigned, checkNonBinary, cancel);
    if (selector.outOfRange || (selector.nonBinary && checkNonBinary))
        return IndexedBitSpan{};
    return selector.value ? std::optional(indexedReadSpan(cell, *selector.value)) : std::nullopt;
}

std::optional<IndexedBitSpan> proveIndexedWrite(const Cell& cell, const auto& readLevel,
                                                const CancellationToken* cancel) {
    if (cell.kind != CellKind::DynInsert || cell.inputs.size() != 3)
        return std::nullopt;
    const auto selector = proveIndex(cell.inputs[1], readLevel, cell.isSigned, cell.ignoreNonBinaryWriteIndex, cancel);
    if (selector.outOfRange || (selector.nonBinary && cell.ignoreNonBinaryWriteIndex))
        return IndexedBitSpan{};
    return selector.value ? std::optional(indexedWriteSpan(cell, *selector.value)) : std::nullopt;
}

std::optional<ConstantEvaluator::IndexedWriteSource> proveIndexedWriteSource(
    const Cell& cell, std::uint32_t outputBit, const auto& readLevel, const auto& readSource,
    const CancellationToken* cancel) {
    if (cell.kind != CellKind::DynInsert || cell.inputs.size() != 3 ||
        outputBit >= std::min(cell.width, cell.inputs[0].width()))
        return std::nullopt;
    const ConstantEvaluator::IndexedWriteSource base{0, outputBit};
    if (!indexedWriteDataBits(cell, outputBit).count)
        return base;
    if (const auto write = proveIndexedWrite(cell, readLevel, cancel)) {
        if (const auto replacement = write->sourceBit(outputBit))
            return ConstantEvaluator::IndexedWriteSource{2, *replacement};
        return base;
    }
    const auto selector = proveIndexedSelector(cell, [&](const SigSpec& signal, std::uint32_t bit) {
        return SelectorBitLevel{readLevel(signal, bit)};
    }, readSource, cancel).domain.bits;
    if (!indexedWriteDataBits(cell, outputBit, selector).count)
        return base;
    return std::nullopt;
}

} // namespace

struct ConstantEvaluator::Result {
    std::optional<Logic> value;
    bool complete = true;
    bool retryable = false;
};

struct ConstantEvaluator::IndexedSelectorProof {
    SelectorProof selector;
    bool verified = false;
};

struct ConstantEvaluator::IndexedProbe {
    // Bound combined address and data-branch tracing the same way as CDC source tracing.
    int remaining = 8192;
    bool retryable = false;
    std::optional<Logic> nonBinarySelector;
    std::optional<BitRef> switchSelector;
    std::array<std::unordered_map<BitRef, bool, BitRefHash>, 2> selectorInputs;
    std::unordered_map<BitRef, std::optional<IndexedSource>, BitRefHash> sources;

    bool take() {
        if (remaining > 0) {
            --remaining;
            return true;
        }
        retryable = true;
        return false;
    }
};

struct ConstantEvaluator::Probe {
    struct FailedVisit {
        std::size_t revision;
        int depth;
        bool complete;
    };
    std::size_t revision = 0;
    // Bound speculative D-to-Q searches through large clocked feedback cones.
    // Already-proven values can still extend a chain without consuming this budget.
    unsigned remainingDataVisits = 0;
    bool checkingClockedData = false;
    std::unordered_set<BitRef, BitRefHash> active;
    std::array<std::unordered_map<BitRef, FailedVisit, BitRefHash>, 2> failed;
    IndexedProbe indexed;
};

std::optional<Logic> ConstantEvaluator::value(const Driver& d) const {
    Probe probe;
    probe.remainingDataVisits = dataVisitLimit_;
    return evaluate(d, 0, probe).value;
}

Driver ConstantEvaluator::driverOf(const BitRef& bit, DriverScope scope) const {
    return view_.driver(bit, [this, scope](const BitRef& at) {
        if (scope == DriverScope::Timing && stop_ && stop_(at))
            return true;
        const auto& body = view_.bodyOf(at.inst);
        if (!body.vendorModel)
            return false;
        // A built-in model can tie an unmodeled output to a placeholder level.
        const auto& net = body.net(at.net);
        const auto* constantOutput = net.findAttr("OPENCDC_CONSTANT_OUTPUT");
        return (net.dir == PortDir::Out || net.dir == PortDir::InOut) &&
               (!constantOutput || constantOutput->value != "1");
    });
}

std::optional<Logic> ConstantEvaluator::value(const BitRef& bit) const {
    return value(driverOf(bit));
}

std::optional<ConstantEvaluator::FixedIndexedRead> ConstantEvaluator::fixedIndexedRead(InstanceId inst,
                                                                                     const Cell& cell) const {
    return proveIndexedRead(cell, [&](const SigSpec& signal, std::uint32_t bit) {
        return value(inst, signal, bit, DriverScope::Physical);
    }, cancel_);
}

std::optional<IndexedBitSpan> ConstantEvaluator::fixedIndexedWrite(InstanceId inst, const Cell& cell) const {
    return proveIndexedWrite(cell, [&](const SigSpec& signal, std::uint32_t bit) {
        return value(inst, signal, bit, DriverScope::Physical);
    }, cancel_);
}

IndexedSelectorBits ConstantEvaluator::indexedSelector(InstanceId inst, const Cell& cell) const {
    Probe probe;
    probe.remainingDataVisits = dataVisitLimit_;
    return proveIndexedSelector(cell, [&](const SigSpec& signal, std::uint32_t bit) {
        const auto known = value(inst, signal, bit, DriverScope::Physical);
        if (!known && definesInvalidAddress(cell))
            if (const auto ref = view_.bitOf(inst, signal, bit))
                return SelectorBitLevel{selectorBinaryLevel(*ref, probe, 0), true};
        return SelectorBitLevel{known};
    }, [&](const SigSpec& signal, std::uint32_t bit) {
        return selectorSource(inst, signal, bit, probe, 0);
    }, cancel_).domain.bits;
}

std::optional<std::pair<BitRef, bool>> ConstantEvaluator::selectorSource(
    InstanceId inst, const SigSpec& signal, std::uint32_t bit, Probe& probe, int depth) const {
    auto ref = view_.bitOf(inst, signal, bit);
    bool inverted = false;
    for (int step = 0; ref && step < 64 && depth + step < 256; ++step) {
        if (cancel_)
            cancel_->checkpoint();
        const auto driver = driverOf(*ref, DriverScope::Physical);
        if (driver.kind == DriverKind::Loop || driver.kind == DriverKind::Undriven ||
            driver.kind == DriverKind::Constant)
            return std::nullopt;
        if (const auto next = selectorForwardedBit(driver, probe, depth + step + 1)) {
            ref = next->first;
            inverted ^= next->second;
            continue;
        }
        return std::pair{driver.bit, inverted};
    }
    return std::nullopt;
}

std::optional<std::pair<BitRef, bool>> ConstantEvaluator::selectorForwardedBit(
    const Driver& driver, Probe& probe, int depth) const {
    if (const auto inverted = view_.inverterInput(driver))
        return std::pair{*inverted, true};
    if (driver.kind != DriverKind::Cell)
        return std::nullopt;
    const auto inst = driver.bit.inst;
    const auto& cell = view_.bodyOf(inst).cells[driver.index];
    const auto level = [&](std::size_t input, std::uint32_t bit) {
        return lookupLevel(inst, cell.inputs[input], bit, probe, depth);
    };
    if (const auto source = forwardedLogicInput(cell, driver.bit.bit, level)) {
        if (const auto ref = view_.bitOf(inst, cell.inputs[source->input], source->bit))
            return std::pair{*ref, source->inverted};
        return std::nullopt;
    }
    // A four-state exact comparison or a two-state conversion may map X/Z to
    // a binary result. Only forward the source when it is itself binary.
    if (cell.kind == CellKind::ToTwoState) {
        const auto ref = view_.bitOf(inst, cell.inputs[0], driver.bit.bit);
        if (ref && selectorInput(*ref, probe, depth, SelectorRequirement::Binary))
            return std::pair{*ref, false};
        return std::nullopt;
    }
    const auto kind = cell.kind;
    if ((kind != CellKind::Eq && kind != CellKind::Ne && kind != CellKind::CaseEq) ||
        cell.inputs.size() != 2 || cell.inputs[0].width() != 1 || cell.inputs[1].width() != 1)
        return std::nullopt;
    const auto left = level(0, 0);
    const auto right = level(1, 0);
    if (left.has_value() == right.has_value())
        return std::nullopt;
    const auto fixed = left ? *left : *right;
    if (!isBinary(fixed))
        return std::nullopt;
    const auto ref = view_.bitOf(inst, cell.inputs[left ? 1 : 0], 0);
    if (ref && (kind != CellKind::CaseEq || selectorInput(*ref, probe, depth, SelectorRequirement::Binary)))
        return std::pair{*ref, (fixed == Logic::L0) != (kind == CellKind::Ne)};
    return std::nullopt;
}

std::optional<ConstantEvaluator::IndexedWriteSource> ConstantEvaluator::indexedWriteSource(
    InstanceId inst, const Cell& cell, std::uint32_t outputBit) const {
    Probe probe;
    probe.remainingDataVisits = dataVisitLimit_;
    return proveIndexedWriteSource(cell, outputBit, [&](const SigSpec& signal, std::uint32_t bit) {
        return value(inst, signal, bit, DriverScope::Physical);
    }, [&](const SigSpec& signal, std::uint32_t bit) {
        return selectorSource(inst, signal, bit, probe, 0);
    }, cancel_);
}

std::optional<Driver> ConstantEvaluator::castIndexedRead(const Driver& driver, DriverScope scope) const {
    if (driver.kind != DriverKind::Cell)
        return std::nullopt;
    const auto& cast = view_.bodyOf(driver.bit.inst).cells[driver.index];
    if (cast.kind != CellKind::ToTwoState)
        return std::nullopt;
    const auto input = view_.bitOf(driver.bit.inst, cast.inputs[0], driver.bit.bit);
    if (!input)
        return std::nullopt;
    const auto source = driverOf(*input, scope);
    if (source.kind == DriverKind::Cell && view_.bodyOf(source.bit.inst).cells[source.index].kind == CellKind::DynSelect)
        return source;
    return std::nullopt;
}

std::optional<std::pair<BitRef, bool>> ConstantEvaluator::staticDdrClock(const Driver& d) const {
    if (d.kind != DriverKind::Cell)
        return std::nullopt;
    const auto& body = view_.bodyOf(d.bit.inst);
    if (!body.vendorModel || (body.name != "ODDRXE" && body.name != "ODDRX1F"))
        return std::nullopt;
    const auto output = body.findNet("Q");
    if (!output || view_.driver({d.bit.inst, *output, 0}).bit != d.bit)
        return std::nullopt;
    const auto portLevel = [&](std::string_view name) -> std::optional<Logic> {
        const auto net = body.findNet(name);
        return net ? value(BitRef{d.bit.inst, *net, 0}) : std::nullopt;
    };
    if (portLevel("RST") != Logic::L0)
        return std::nullopt;
    const auto first = portLevel("D0");
    const auto second = portLevel("D1");
    const auto clock = body.findNet("SCLK");
    if (!clock || !first || !second || !isBinary(*first) || !isBinary(*second) || first == second)
        return std::nullopt;
    // Both fixed phase values repeat once the DDR pipeline has sampled them.
    return std::pair{BitRef{d.bit.inst, *clock, 0}, *first == Logic::L0};
}

std::optional<std::pair<BitRef, bool>> ConstantEvaluator::basicForwardedBit(const Driver& d) const {
    if (const auto inverted = view_.inverterInput(d))
        return std::pair{*inverted, true};
    if (d.kind != DriverKind::Cell)
        return std::nullopt;
    const auto& cell = view_.bodyOf(d.bit.inst).cells[d.index];
    const auto kind = scalarGateKind(cell);
    if (kind == CellKind::Mux)
        if (const auto clock = staticDdrClock(d))
            return clock;
    const auto from = [&](std::size_t input, std::uint32_t index, bool inverted = false)
        -> std::optional<std::pair<BitRef, bool>> {
        if (const auto bit = view_.bitOf(d.bit.inst, cell.inputs[input], index))
            return std::pair{*bit, inverted};
        return std::nullopt;
    };
    const auto level = [&](std::size_t input, std::uint32_t index) {
        return value(d.bit.inst, cell.inputs[input], index);
    };
    if (kind == CellKind::ToTwoState) {
        if (castIndexedRead(d))
            return std::nullopt;
        const auto known = level(0, d.bit.bit);
        return known && !isBinary(*known) ? std::nullopt : from(0, d.bit.bit);
    }
    if (kind == CellKind::DynSelect) {
        const auto read = fixedIndexedRead(d.bit.inst, cell);
        const auto bit = read ? read->sourceBit(d.bit.bit) : std::nullopt;
        return bit ? from(0, *bit) : std::nullopt;
    }
    if (kind == CellKind::DynInsert) {
        if (const auto source = indexedWriteSource(d.bit.inst, cell, d.bit.bit))
            return from(source->input, source->bit);
        return std::nullopt;
    }
    if (const auto source = forwardedLogicInput(cell, d.bit.bit, level))
        return from(source->input, source->bit, source->inverted);
    return std::nullopt;
}

std::optional<Logic> ConstantEvaluator::lookupLevel(InstanceId inst, const SigSpec& signal, std::uint32_t bit,
                                                     Probe& probe, int depth) const {
    if (!probe.indexed.take())
        return std::nullopt;
    if (cancel_ && probe.indexed.remaining % 256 == 0)
        cancel_->checkpoint();
    if (const auto ref = view_.bitOf(inst, signal, bit)) {
        const auto result = evaluate(driverOf(*ref, DriverScope::Physical), depth, probe, DriverScope::Physical);
        probe.indexed.retryable |= result.retryable || !result.complete;
        return result.value;
    }
    return DesignView::constBit(signal, bit);
}

bool ConstantEvaluator::selectorInput(const BitRef& bit, Probe& probe, int depth,
                                      SelectorRequirement requirement) const {
    auto& indexed = probe.indexed;
    if (!indexed.take())
        return false;
    if (cancel_ && indexed.remaining % 256 == 0)
        cancel_->checkpoint();
    // A timing declaration ends clock tracing but does not drive an address.
    const auto driver = driverOf(bit, DriverScope::Physical);
    if (driver.kind == DriverKind::PrimaryInput || driver.kind == DriverKind::Register ||
        driver.kind == DriverKind::Latch)
        return true;
    const auto result = evaluate(driver, depth, probe, DriverScope::Physical);
    indexed.retryable |= result.retryable || !result.complete;
    if (result.value)
        return requirement == SelectorRequirement::Driven || isBinary(*result.value);
    if (driver.kind != DriverKind::Cell)
        return false;
    if (depth >= 256 || probe.active.contains(driver.bit))
        return false;
    auto& inputs = indexed.selectorInputs[static_cast<std::size_t>(requirement)];
    const auto [found, inserted] = inputs.try_emplace(driver.bit, false);
    if (!inserted)
        return found->second;
    const auto& cell = view_.bodyOf(driver.bit.inst).cells[driver.index];
    const auto readLevel = [&](const SigSpec& signal, std::uint32_t offset) {
        return lookupLevel(driver.bit.inst, signal, offset, probe, depth + 1);
    };
    const auto verifyBit = [&](InstanceId inst, const SigSpec& signal, std::uint32_t offset,
                               SelectorRequirement expected) {
        if (!indexed.take())
            return false;
        if (cancel_ && indexed.remaining % 256 == 0)
            cancel_->checkpoint();
        if (const auto ref = view_.bitOf(inst, signal, offset))
            return selectorInput(*ref, probe, depth + 1, expected);
        return expected == SelectorRequirement::Driven || isBinary(DesignView::constBit(signal, offset));
    };
    const auto prove = [&] {
        if (cell.kind == CellKind::DynSelect || cell.kind == CellKind::DynInsert ||
            (cell.kind == CellKind::ToTwoState && castIndexedRead(driver, DriverScope::Physical))) {
            const auto choices = indexedChoices(driver, probe, depth + 1, DriverScope::Physical);
            if (!choices || (!choices->bitComplete && !choices->zeroFallback() &&
                             !(requirement == SelectorRequirement::Driven && choices->fallback)))
                return false;
            const auto& source = choices->indexedDriver;
            const auto& indexedCell = view_.bodyOf(source.bit.inst).cells[source.index];
            const auto expected = choices->castDataToTwoState ? SelectorRequirement::Driven : requirement;
            return choices->visitSources([&](std::size_t arm, std::uint32_t offset) {
                return verifyBit(source.bit.inst, indexedCell.inputs[arm], offset, expected);
            });
        }
        if (cell.kind == CellKind::Mux)
            if (const auto select = readLevel(cell.inputs[2], 0); select && isBinary(*select))
                return verifyBit(driver.bit.inst, cell.inputs[*select == Logic::L1 ? 1 : 0], driver.bit.bit,
                                 requirement);
        if (cell.kind == CellKind::CaseEq || cell.kind == CellKind::CaseZEq || cell.kind == CellKind::CaseXEq) {
            if (cell.inputs.size() != 2 || cell.inputs[0].empty() || cell.inputs[0].width() != cell.inputs[1].width())
                return false;
            const auto& left = cell.inputs[0];
            const auto& right = cell.inputs[1];
            for (std::uint32_t offset = 0; offset < left.width(); ++offset) {
                if (cell.kind != CellKind::CaseEq &&
                    (caseBitMatch(cell.kind, readLevel(left, offset), std::nullopt) == true ||
                     caseBitMatch(cell.kind, std::nullopt, readLevel(right, offset)) == true))
                    continue;
                if (!verifyBit(driver.bit.inst, left, offset, SelectorRequirement::Driven) ||
                    !verifyBit(driver.bit.inst, right, offset, SelectorRequirement::Driven))
                    return false;
            }
            return true;
        }
        // These operators have binary results whenever their inputs are
        // binary. A potentially invalid read, unresolved driver or opaque
        // operation cannot justify treating the selector as binary.
        switch (cell.kind) {
            case CellKind::Not: case CellKind::Neg: case CellKind::ToTwoState:
            case CellKind::And: case CellKind::Or: case CellKind::Xor: case CellKind::Xnor:
            case CellKind::ReduceAnd: case CellKind::ReduceOr: case CellKind::ReduceXor:
            case CellKind::LogicNot: case CellKind::LogicAnd: case CellKind::LogicOr:
            case CellKind::Add: case CellKind::Sub: case CellKind::Mul:
            case CellKind::Shl: case CellKind::Shr: case CellKind::Sshr:
            case CellKind::Eq: case CellKind::Ne: case CellKind::Lt: case CellKind::Le:
            case CellKind::Gt: case CellKind::Ge: case CellKind::Mux:
                break;
            default:
                return false;
        }
        const auto expected = cell.kind == CellKind::ToTwoState ? SelectorRequirement::Driven : requirement;
        for (std::size_t i = 0; i < cell.inputs.size(); ++i) {
            const auto& input = cell.inputs[i];
            const bool perBit = bitDependency(cell.kind) == BitDep::Bitwise && (cell.kind != CellKind::Mux || i < 2);
            const auto first = perBit ? driver.bit.bit : 0u;
            const auto end = perBit ? first + 1 : input.width();
            for (auto offset = first; offset < end; ++offset)
                if (!verifyBit(driver.bit.inst, input, offset, expected))
                    return false;
        }
        return true;
    };
    const bool binary = prove();
    if (binary)
        inputs.at(driver.bit) = true;
    else
        inputs.erase(driver.bit);
    return binary;
}

std::optional<ConstantEvaluator::IndexedSource> ConstantEvaluator::indexedLeaf(
    BitRef bit, Probe& probe, int depth) const {
    bool inverted = false;
    const auto constant = [&](Logic level) -> IndexedSource {
        if (inverted)
            level = !isBinary(level) ? Logic::X : level == Logic::L0 ? Logic::L1 : Logic::L0;
        return {std::nullopt, level, false};
    };
    for (; depth < 256 && probe.indexed.take(); ++depth) {
        if (cancel_)
            cancel_->checkpoint();
        const auto driver = driverOf(bit);
        const auto result = evaluate(driver, depth, probe);
        if (result.value)
            return constant(*result.value);
        if (driver.kind == DriverKind::Loop || driver.kind == DriverKind::Constant)
            return std::nullopt;
        if (driver.kind == DriverKind::Undriven && !(stop_ && stop_(driver.bit)))
            return std::nullopt;
        if (driver.kind == DriverKind::Cell) {
            const auto& cell = view_.bodyOf(driver.bit.inst).cells[driver.index];
            if (cell.kind == CellKind::DynSelect) {
                if (const auto read = fixedIndexedRead(driver.bit.inst, cell)) {
                    // Keep a partially invalid child visible to clock tracing.
                    if (read->width != cell.width && !cell.usesZeroReadPadding())
                        return IndexedSource{driver.bit, Logic::X, inverted};
                }
                else if (auto source = equivalentIndexedSource(driver, probe, depth + 1)) {
                    if (!source->bit)
                        return constant(source->constant);
                    source->inverted ^= inverted;
                    return source;
                }
                else
                    return std::nullopt;
            }
        }
        if (const auto next = basicForwardedBit(driver)) {
            bit = next->first;
            inverted ^= next->second;
            continue;
        }
        if (driver.kind == DriverKind::Cell &&
            (view_.bodyOf(driver.bit.inst).cells[driver.index].kind == CellKind::DynInsert || castIndexedRead(driver)))
            if (auto source = equivalentIndexedSource(driver, probe, depth + 1)) {
                if (!source->bit)
                    return constant(source->constant);
                source->inverted ^= inverted;
                return source;
            }
        return IndexedSource{driver.bit, Logic::X, inverted};
    }
    return std::nullopt;
}

std::optional<Logic> ConstantEvaluator::selectorBinaryLevel(const BitRef& bit, Probe& probe, int depth) const {
    if (depth >= 256 || !probe.indexed.take())
        return std::nullopt;
    const auto driver = driverOf(bit, DriverScope::Physical);
    if (driver.kind != DriverKind::Cell || probe.active.contains(driver.bit))
        return std::nullopt;
    const auto& cell = view_.bodyOf(driver.bit.inst).cells[driver.index];
    if (cell.kind != CellKind::DynSelect && cell.kind != CellKind::DynInsert && cell.kind != CellKind::ToTwoState)
        return std::nullopt;
    const auto choices = indexedChoices(driver, probe, depth + 1, DriverScope::Physical);
    if (!choices || (!choices->bitComplete && !choices->fallback))
        return std::nullopt;
    // X/Z do not select an element. Compare the levels on the remaining
    // numeric branches, keeping any skipped-write base or zero fill.
    auto common = choices->zeroFallback() ? std::optional(Logic::L0) : std::nullopt;
    const auto& source = choices->indexedDriver;
    const auto& indexed = view_.bodyOf(source.bit.inst).cells[source.index];
    const bool complete = choices->visitSources([&](std::size_t input, std::uint32_t pos) {
        auto value = lookupLevel(source.bit.inst, indexed.inputs[input], pos, probe, depth + 1);
        if (!value)
            return false;
        if (!isBinary(*value)) {
            if (!choices->castDataToTwoState)
                return true;
            value = Logic::L0;
        }
        if (common && common != value)
            return false;
        common = value;
        return true;
    });
    // For a conditional address proof, X denotes an empty numeric set.
    return complete ? std::optional(common.value_or(Logic::X)) : std::nullopt;
}

ConstantEvaluator::IndexedSelectorProof ConstantEvaluator::indexedSelectorProof(
    InstanceId inst, const Cell& cell, Probe& probe, int depth, std::vector<BitRef>* dependencies) const {
    auto& indexed = probe.indexed;
    if (depth >= 256 || cell.inputs[1].width() > static_cast<std::uint32_t>(indexed.remaining)) {
        indexed.retryable = true;
        return {};
    }
    if (cell.inputs[1].empty())
        return {};
    const bool acceptsInvalidAddress = definesInvalidAddress(cell);
    bool verified = true;
    bool canBeNonBinary = false;
    auto selector = proveIndexedSelector(cell, [&](const SigSpec& signal, std::uint32_t bit) {
        const auto level = lookupLevel(inst, signal, bit, probe, depth + 1);
        if (indexed.remaining == 0 && !level) {
            indexed.retryable = true;
            verified = false;
            return SelectorBitLevel{};
        }
        if (!level && verified) {
            const auto ref = view_.bitOf(inst, signal, bit);
            verified = ref && selectorInput(*ref, probe, depth + 1, SelectorRequirement::Binary);
            bool nonBinary = false;
            if (!verified && acceptsInvalidAddress && ref &&
                selectorInput(*ref, probe, depth + 1, SelectorRequirement::Driven)) {
                canBeNonBinary = nonBinary = true;
                verified = true;
            }
            if (verified && dependencies && std::ranges::find(*dependencies, *ref) == dependencies->end())
                dependencies->push_back(*ref);
            if (nonBinary)
                return SelectorBitLevel{selectorBinaryLevel(*ref, probe, depth + 1), true};
        }
        return SelectorBitLevel{level};
    }, [&](const SigSpec& signal, std::uint32_t bit) {
        return selectorSource(inst, signal, bit, probe, depth + 1);
    }, cancel_);
    if (depth == 0 && !cell.ignoreNonBinaryWriteIndex && !cell.usesZeroReadPadding())
        indexed.nonBinarySelector = selector.nonBinary;
    selector.domain.hasNonBinaryEncoding |= canBeNonBinary;
    verified &= !selector.nonBinary;
    return {std::move(selector), verified};
}

std::optional<ConstantEvaluator::IndexedSelectorDomain> ConstantEvaluator::indexedAddressDomain(
    InstanceId inst, const Cell& cell) const {
    if (cell.inputs.size() < 2)
        return std::nullopt;
    Probe probe;
    probe.remainingDataVisits = dataVisitLimit_;
    const auto proof = indexedSelectorProof(inst, cell, probe, 0);
    if (!proof.verified && !(proof.selector.onlyNonBinary && definesInvalidAddress(cell)))
        return std::nullopt;
    return proof.selector.domain;
}

std::optional<ConstantEvaluator::IndexedChoices> ConstantEvaluator::indexedChoices(
    const Driver& driver, Probe& probe, int depth, DriverScope scope) const {
    if (driver.kind != DriverKind::Cell)
        return std::nullopt;
    if (!probe.indexed.take() || depth >= 256) {
        probe.indexed.retryable = true;
        return std::nullopt;
    }
    const auto cast = castIndexedRead(driver, scope);
    const auto& source = cast ? *cast : driver;
    const auto& cell = view_.bodyOf(source.bit.inst).cells[source.index];
    const bool write = cell.kind == CellKind::DynInsert;
    if (write ? cell.inputs.size() != 3 || driver.bit.bit >= std::min(cell.width, cell.inputs[0].width())
              : cell.kind != CellKind::DynSelect || cell.inputs.size() != 2)
        return std::nullopt;
    IndexedChoices choices;
    choices.indexedDriver = source;
    if (write) {
        choices.dataInput = 2;
        choices.retainedBit = driver.bit.bit;
        choices.bitComplete = choices.complete = true;
        if (!indexedWriteDataBits(cell, driver.bit.bit).count)
            return choices;
    }
    const auto nativePadding = cell.readPadding();
    const auto proof = indexedSelectorProof(source.bit.inst, cell, probe, depth, &choices.selectors);
    const auto& domain = proof.selector.domain;
    if (write) {
        choices.data = indexedWriteDataBits(cell, driver.bit.bit, domain.bits);
        if (!choices.data.count)
            return choices;
        if (!proof.verified)
            return std::nullopt;
        // When some addresses miss this bit, the original value can survive.
        if (domain.covers(choices.data))
            choices.retainedBit.reset();
        return choices;
    }
    const auto padding = cast ? std::optional(Logic::L0) : nativePadding;
    choices.zeroRead = padding == Logic::L0;
    choices.addressMayBeNonBinary = domain.hasNonBinaryEncoding;
    choices.castDataToTwoState = cast || cell.indexedReadFill == IndexedReadFill::CastToTwoState;
    if (padding && proof.selector.onlyNonBinary) {
        if (choices.zeroRead && depth == 0)
            probe.indexed.nonBinarySelector.reset();
        choices.selectors.clear();
        choices.fallback = padding;
        return choices;
    }
    if (!proof.verified)
        return std::nullopt;
    choices.data = indexedReadDataBits(cell, source.bit.bit, domain.bits);
    // Each legal selector encoding contributes one source bit. A smaller
    // count means at least one possible address would produce padding or X.
    const bool bitInRange = domain.coversBinary(choices.data);
    choices.addressMayBeOutOfRange = !bitInRange;
    if (bitInRange) {
        // Both endpoints must be covered for every encoding of a packed slice.
        for (const auto edge : {0u, cell.width - 1})
            if (edge != source.bit.bit && indexedReadDataBits(cell, edge, domain.bits).count != choices.data.count)
                choices.addressMayBeOutOfRange = true;
    }
    choices.bitComplete = bitInRange && !choices.addressMayBeNonBinary;
    choices.complete = !choices.addressMayBeOutOfRange && !choices.addressMayBeNonBinary;
    if (!choices.bitComplete)
        choices.fallback = padding;
    return choices;
}

std::optional<ConstantEvaluator::IndexedChoices> ConstantEvaluator::indexedChoices(const Driver& driver) const {
    Probe probe;
    probe.remainingDataVisits = dataVisitLimit_;
    return indexedChoices(driver, probe, 0);
}

std::optional<ConstantEvaluator::IndexedSource> ConstantEvaluator::equivalentIndexedSource(
    const Driver& driver, Probe& probe, int depth) const {
    auto& indexed = probe.indexed;
    if (driver.kind != DriverKind::Cell)
        return std::nullopt;
    const auto& cell = view_.bodyOf(driver.bit.inst).cells[driver.index];
    if (cell.kind != CellKind::DynSelect && cell.kind != CellKind::DynInsert && cell.kind != CellKind::ToTwoState)
        return std::nullopt;
    const auto [found, inserted] = indexed.sources.try_emplace(driver.bit);
    if (!inserted)
        return found->second;
    const auto choices = indexedChoices(driver, probe, depth);
    if (!choices)
        return std::nullopt;
    if (depth == 0 && choices->canSwitch() && !choices->selectors.empty())
        indexed.switchSelector = choices->selectors.front();
    if (!choices->complete && !choices->zeroRead)
        return std::nullopt;
    const auto& access = choices->indexedDriver;
    const auto& indexedCell = view_.bodyOf(access.bit.inst).cells[access.index];
    std::optional<IndexedSource> common = choices->zeroFallback()
                                              ? std::optional(IndexedSource{std::nullopt, Logic::L0})
                                              : std::nullopt;
    if (!choices->visitSources([&](std::size_t arm, std::uint32_t bit) {
        if (!indexed.take())
            return false;
        if (cancel_ && indexed.remaining % 256 == 0)
            cancel_->checkpoint();
        const auto& input = indexedCell.inputs[arm];
        const auto ref = view_.bitOf(access.bit.inst, input, bit);
        auto source = ref ? indexedLeaf(*ref, probe, depth + 1)
                          : std::optional(IndexedSource{std::nullopt, DesignView::constBit(input, bit)});
        if (source && !source->bit && choices->castDataToTwoState && !isBinary(source->constant))
            source->constant = Logic::L0;
        if (!source || (common && common != source))
            return false;
        common = source;
        return true;
    }))
        return std::nullopt;
    indexed.sources.at(driver.bit) = common;
    return common;
}

std::optional<ConstantEvaluator::IndexedSource> ConstantEvaluator::equivalentIndexedSource(const Driver& driver) const {
    Probe probe;
    probe.remainingDataVisits = dataVisitLimit_;
    return equivalentIndexedSource(driver, probe, 0);
}

std::optional<std::pair<BitRef, bool>> ConstantEvaluator::forwardedBit(const Driver& driver) const {
    if (const auto direct = basicForwardedBit(driver))
        return direct;
    if (const auto source = equivalentIndexedSource(driver); source && source->bit)
        return std::pair{*source->bit, source->inverted};
    return std::nullopt;
}

std::optional<ClockSourceIssue> ConstantEvaluator::clockSourceIssue(const BitRef& bit) const {
    using Kind = ClockSourceIssue::Kind;
    if (const auto known = value(bit))
        return ClockSourceIssue{Kind::Constant, *known};
    auto candidate = bit;
    bool inverted = false;
    for (int depth = 0; depth < 256; ++depth) {
        if (cancel_)
            cancel_->checkpoint();
        const auto driver = driverOf(candidate);
        if (driver.kind != DriverKind::Cell)
            break;
        const auto& cell = view_.bodyOf(driver.bit.inst).cells[driver.index];
        const auto kind = scalarGateKind(cell);
        const auto level = [&](std::size_t input, std::uint32_t index) {
            return value(driver.bit.inst, cell.inputs[input], index);
        };
        if (kind == CellKind::DynInsert || (kind == CellKind::DynSelect && !fixedIndexedRead(driver.bit.inst, cell)) ||
            castIndexedRead(driver)) {
            Probe probe;
            probe.remainingDataVisits = dataVisitLimit_;
            if (const auto source = equivalentIndexedSource(driver, probe, 0)) {
                if (!source->bit) {
                    const auto effective = inverted ? gateValue(CellKind::Xor, source->constant, Logic::L1)
                                                    : source->constant;
                    return ClockSourceIssue{Kind::Constant, effective};
                }
                inverted ^= source->inverted;
                candidate = *source->bit;
                continue;
            }
            if (probe.indexed.nonBinarySelector)
                return ClockSourceIssue{Kind::MuxSelect, *probe.indexed.nonBinarySelector};
            if (probe.indexed.switchSelector)
                return ClockSourceIssue{Kind::IndexedSwitch, Logic::X, probe.indexed.switchSelector};
            break;
        }
        if (kind == CellKind::Mux) {
            const auto select = level(2, 0);
            if (select && !isBinary(*select)) {
                const auto low = view_.bitOf(driver.bit.inst, cell.inputs[0], driver.bit.bit);
                const auto high = view_.bitOf(driver.bit.inst, cell.inputs[1], driver.bit.bit);
                if (low && high) {
                    const auto lowDriver = driverOf(*low);
                    if (lowDriver.kind != DriverKind::Loop && lowDriver.bit == driverOf(*high).bit) {
                        candidate = *low;
                        continue;
                    }
                }
                return ClockSourceIssue{Kind::MuxSelect, *select};
            }
            if (!select)
                for (std::size_t arm : {0u, 1u})
                    if (const auto data = level(arm, driver.bit.bit); data && !isBinary(*data))
                        return ClockSourceIssue{Kind::MuxArm, *data};
        }
        else if (kind == CellKind::And || kind == CellKind::Or || kind == CellKind::Xor || kind == CellKind::Xnor) {
            for (std::size_t input : {0u, 1u})
                if (const auto data = level(input, driver.bit.bit); data && !isBinary(*data))
                    return ClockSourceIssue{Kind::GateOperand, *data};
        }
        const auto next = forwardedBit(driver);
        if (!next)
            break;
        inverted ^= next->second;
        candidate = next->first;
    }
    return std::nullopt;
}

std::optional<BitRef> ConstantEvaluator::asynchronousRegisterClock(const BitRef& bit) const {
    auto driver = view_.driver(bit);
    for (int depth = 0; driver.kind == DriverKind::Cell && depth < 256; ++depth) {
        const auto forwarded = forwardedBit(driver);
        if (!forwarded)
            return std::nullopt;
        driver = view_.driver(forwarded->first);
    }
    if (driver.kind != DriverKind::Register)
        return std::nullopt;
    const auto& body = view_.bodyOf(driver.bit.inst);
    if (body.vendorModel)
        return std::nullopt;
    const auto& reg = body.registers.at(driver.index);
    if (reg.asyncResets.empty())
        return std::nullopt;
    std::uint32_t offset = 0;
    for (; offset < reg.q.width(); ++offset)
        if (view_.bitOf(driver.bit.inst, reg.q, offset) == driver.bit)
            break;
    if (offset == reg.q.width())
        return std::nullopt;
    const auto level = [&](const SigSpec& signal, std::uint32_t bitOffset) {
        return value(driver.bit.inst, signal, bitOffset);
    };
    for (const auto& reset : reg.asyncResets) {
        const auto active = resetActiveAt(reset, level(reset.signal, 0));
        if (active == false)
            continue;
        if (reset.qualifiedSignal.empty() || effectiveResetActive(reset, level) != false) {
            const auto loaded = view_.bitOf(driver.bit.inst, reset.value, offset);
            if (!loaded || view_.driver(*loaded).bit != driver.bit)
                return driver.bit;
        }
        if (active == true)
            break;
    }
    return std::nullopt;
}

std::optional<Logic> ConstantEvaluator::value(InstanceId inst, const SigSpec& signal, std::uint32_t bit) const {
    return value(inst, signal, bit, DriverScope::Timing);
}

std::optional<Logic> ConstantEvaluator::value(InstanceId inst, const SigSpec& signal, std::uint32_t bit,
                                             DriverScope scope) const {
    if (const auto ref = view_.bitOf(inst, signal, bit)) {
        Probe probe;
        probe.remainingDataVisits = dataVisitLimit_;
        return evaluate(driverOf(*ref, scope), 0, probe, scope).value;
    }
    return DesignView::constBit(signal, bit);
}

ConstantEvaluator::Result ConstantEvaluator::evaluate(const Driver& d, int depth, Probe& probe,
                                                       DriverScope scope) const {
    if (d.kind == DriverKind::Constant)
        return {d.constant};
    if (d.kind != DriverKind::Cell && d.kind != DriverKind::Register)
        return {};
    if (cancel_)
        cancel_->checkpoint();
    // Values reached through a declared clock cannot stand in for timing-scoped proofs.
    const auto slot = stop_ ? static_cast<std::size_t>(scope) : 0u;
    auto& memo = memo_[slot];
    auto& failed = probe.failed[slot];
    if (const auto it = memo.find(d.bit); it != memo.end())
        return {it->second};
    if (!proveRegisters_ && d.kind == DriverKind::Register)
        return {};
    if (const auto it = failed.find(d.bit); it != failed.end() &&
        it->second.revision == probe.revision && it->second.depth <= depth)
        return {std::nullopt, it->second.complete, true};
    if (probe.checkingClockedData) {
        if (probe.remainingDataVisits == 0)
            return {std::nullopt, false, true};
        --probe.remainingDataVisits;
    }
    if (depth >= 256 || !probe.active.insert(d.bit).second)
        return {std::nullopt, false, true};

    const auto revision = probe.revision;
    const auto& body = view_.bodyOf(d.bit.inst);
    bool complete = true;
    bool retryable = false;
    const auto readScopedBit = [&](const BitRef& ref, DriverScope inputScope) {
        const auto result = evaluate(driverOf(ref, inputScope), depth + 1, probe, inputScope);
        complete = complete && result.complete;
        retryable = retryable || result.retryable;
        return result.value;
    };
    const auto readBit = [&](const BitRef& ref) { return readScopedBit(ref, scope); };
    const auto readScopedLevel = [&](const SigSpec& signal, std::uint32_t bit, DriverScope inputScope) {
        if (const auto ref = view_.bitOf(d.bit.inst, signal, bit))
            return readScopedBit(*ref, inputScope);
        return std::optional(DesignView::constBit(signal, bit));
    };
    const auto readLevel = [&](const SigSpec& signal, std::uint32_t bit) {
        return readScopedLevel(signal, bit, scope);
    };
    const auto readSelectorLevel = [&](const SigSpec& signal, std::uint32_t bit) {
        return readScopedLevel(signal, bit, DriverScope::Physical);
    };
    const auto evaluateDriver = [&]() -> std::optional<Logic> {
        if (d.kind == DriverKind::Register) {
            const auto& net = body.net(d.bit.net);
            // Vendor models can use synthetic registers to represent a clock domain.
            // Their RTL initializer does not establish the hardware start-up state.
            if (body.vendorModel || !net.init || d.bit.bit >= net.init->width() || !isBinary((*net.init)[d.bit.bit]) ||
                net.findAttr("OPENCDC_CLOCK_DIVIDE_PORT") || net.findAttr("OPENCDC_CLOCK_PERIOD") ||
                net.findAttr("OPENCDC_MODEL_ACTIVITY"))
                return std::nullopt;
            const auto& reg = body.registers[d.index];
            const auto initial = (*net.init)[d.bit.bit];
            const auto offset = d.bit.bit - reg.q.chunks().front().offset;
            const auto keepsInitial = [&](const SigSpec& value) {
                const auto loaded = view_.bitOf(d.bit.inst, value, offset);
                return loaded ? *loaded == d.bit : DesignView::constBit(value, offset) == initial;
            };
            // A reachable asynchronous write can defeat any clocked proof.
            // A known asserted mask also makes all lower-priority writes unreachable.
            for (const auto& reset : reg.asyncResets) {
                const auto active = resetActiveAt(reset, readLevel(reset.signal, 0));
                if (active == false)
                    continue;
                if ((reset.qualifiedSignal.empty() || effectiveResetActive(reset, readLevel) != false) &&
                    !keepsInitial(reset.value))
                    return std::nullopt;
                if (active == true)
                    return initial;
            }
            const auto clockLevel = readLevel(reg.clock.signal, 0);
            if (clockLevel && isBinary(*clockLevel))
                return initial;
            const auto dataKeepsInitial = [&] {
                const bool wasCheckingData = probe.checkingClockedData;
                probe.checkingClockedData = true;
                const auto level = readLevel(reg.d, offset);
                probe.checkingClockedData = wasCheckingData;
                return level == initial;
            };
            const bool registerProofComplete = complete;
            const auto syncActive = reg.syncReset
                ? resetActiveAt(*reg.syncReset, readLevel(reg.syncReset->signal, 0)) : std::optional{false};
            const bool syncKeepsInitial = !reg.syncReset || syncActive == false || keepsInitial(reg.syncReset->value);
            const bool clockedInvariant = syncKeepsInitial &&
                (syncActive == true || keepsInitial(reg.d) ||
                 (reg.enable && readLevel(*reg.enable, 0) == Logic::L0) || dataKeepsInitial());
            // Feedback through clocked inputs crosses storage. An unsuccessful
            // proof of a clocked hold must not make Q a combinational cycle.
            // Retry the proof later if this probe cut one of its dependencies.
            complete = registerProofComplete;
            return clockedInvariant ? std::optional{initial} : std::nullopt;
        }
        const Cell& cell = body.cells[d.index];
        const auto outputBit = d.bit.bit;
        const CellKind kind = scalarGateKind(cell);
        const auto operand = [&](std::size_t index, std::uint32_t bit) {
            return readLevel(cell.inputs[index], bit);
        };
        const auto indexedValue = [&](const Driver& access, bool cast) -> std::optional<Logic> {
            const auto& read = view_.bodyOf(access.bit.inst).cells[access.index];
            const auto levelAt = [&](const SigSpec& signal, std::uint32_t bit, DriverScope inputScope) {
                if (const auto ref = view_.bitOf(access.bit.inst, signal, bit))
                    return readScopedBit(*ref, inputScope);
                return std::optional(DesignView::constBit(signal, bit));
            };
            const auto readData = [&](std::uint32_t bit) {
                const auto level = levelAt(read.inputs[0], bit, scope);
                if (level && (cast || read.indexedReadFill == IndexedReadFill::CastToTwoState) && !isBinary(*level))
                    return std::optional(Logic::L0);
                return level;
            };
            const auto padding = cast ? std::optional(Logic::L0) : read.readPadding();
            const auto span = proveIndexedRead(read, [&](const SigSpec& selector, std::uint32_t bit) {
                return levelAt(selector, bit, DriverScope::Physical);
            }, cancel_, padding.has_value());
            if (span) {
                if (span->width < read.width && !padding)
                    return std::nullopt;
                const auto input = span->sourceBit(access.bit.bit);
                return input ? readData(*input) : padding;
            }
            // Keep addresses and data within the same bounded proof.
            const auto choices = indexedChoices(d, probe, depth, scope);
            retryable |= probe.indexed.retryable;
            if (!choices || (!choices->complete && !padding))
                return std::nullopt;
            auto common = choices->fallback;
            const auto& data = choices->data;
            for (auto bit = data.atOrAfter(0); bit; bit = data.atOrAfter(*bit + 1)) {
                if (!probe.indexed.take()) {
                    retryable = true;
                    return std::nullopt;
                }
                if (cancel_ && probe.indexed.remaining % 256 == 0)
                    cancel_->checkpoint();
                const auto level = readData(*bit);
                if (!level || (common && common != level))
                    return std::nullopt;
                common = level;
            }
            return common;
        };
        const auto reduce = [&](const SigSpec& signal, CellKind operation) -> std::optional<Logic> {
            const auto blocker = blockingLevel(operation);
            bool dynamic = false;
            bool nonBinary = false;
            bool odd = false;
            for (const auto& chunk : signal.chunks()) {
                for (std::uint32_t bit = 0; bit < chunk.width; ++bit) {
                    if (cancel_ && bit % 256 == 0)
                        cancel_->checkpoint();
                    const auto level = chunk.isConst() ? std::optional(chunk.constant[bit])
                                                       : readBit({d.bit.inst, chunk.net, chunk.offset + bit});
                    if (blocker && level == blocker)
                        return blocker;
                    if (!level)
                        dynamic = true;
                    else if (!isBinary(*level))
                        nonBinary = true;
                    else if (operation == CellKind::Xor)
                        odd ^= *level == Logic::L1;
                }
            }
            if (dynamic)
                return std::nullopt;
            if (nonBinary)
                return Logic::X;
            return operation == CellKind::And || odd ? Logic::L1 : Logic::L0;
        };
        const auto invert = [](std::optional<Logic> level) -> std::optional<Logic> {
            if (!level)
                return std::nullopt;
            if (!isBinary(*level))
                return Logic::X;
            return *level == Logic::L0 ? Logic::L1 : Logic::L0;
        };
        switch (kind) {
            case CellKind::Eq:
            case CellKind::Ne: {
                if (cell.inputs.size() != 2 || cell.inputs[0].width() == 0 || cell.inputs[1].width() == 0)
                    return std::nullopt;
                if (outputBit != 0)
                    return Logic::L0;
                const auto extended = [&](std::size_t index, std::uint32_t bit) -> std::optional<Logic> {
                    const auto width = cell.inputs[index].width();
                    if (bit < width)
                        return operand(index, bit);
                    return cell.isSigned ? operand(index, width - 1) : std::optional{Logic::L0};
                };
                const auto width = std::max(cell.inputs[0].width(), cell.inputs[1].width());
                bool allBinary = true;
                for (std::uint32_t bit = 0; bit < width; ++bit) {
                    if (cancel_ && bit % 256 == 0)
                        cancel_->checkpoint();
                    const auto a = extended(0, bit);
                    const auto b = extended(1, bit);
                    if (!a || !b || !isBinary(*a) || !isBinary(*b)) {
                        allBinary = false;
                        continue;
                    }
                    // A known mismatch decides equality even when other
                    // positions are dynamic or contain X/Z.
                    if (a != b)
                        return kind == CellKind::Eq ? Logic::L0 : Logic::L1;
                }
                if (allBinary)
                    return kind == CellKind::Eq ? Logic::L1 : Logic::L0;
                return std::nullopt;
            }
            case CellKind::CaseInferredDefault:
            case CellKind::CaseZInferredDefault:
                for (std::uint32_t bit = 0; bit < cell.inputs[1].width(); ++bit) {
                    if (cancel_ && bit % 256 == 0)
                        cancel_->checkpoint();
                    if (const auto level = operand(1, bit); level && caseDefaultNeedsMatch(kind, *level))
                        return operand(0, 0);
                }
                // An unresolved signal retains the binary synthesis
                // assumption. A circular proof cannot establish it.
                return complete ? std::optional{Logic::L1} : std::nullopt;
            case CellKind::CaseEq:
            case CellKind::CaseZEq:
            case CellKind::CaseXEq: {
                if (cell.inputs.size() != 2 || cell.inputs[0].empty() ||
                    cell.inputs[0].width() != cell.inputs[1].width())
                    return std::nullopt;
                bool dynamic = false;
                for (std::uint32_t bit = 0; bit < cell.inputs[1].width(); ++bit) {
                    if (cancel_ && bit % 256 == 0)
                        cancel_->checkpoint();
                    const auto left = operand(0, bit);
                    if (caseBitMatch(kind, left, std::nullopt) == true)
                        continue;
                    const auto match = caseBitMatch(kind, left, operand(1, bit));
                    if (match == false)
                        return Logic::L0;
                    dynamic |= !match;
                }
                return dynamic ? std::nullopt : std::optional{Logic::L1};
            }
            case CellKind::EqWildRight: {
                if (cell.inputs.size() != 2 || cell.inputs[0].empty() ||
                    cell.inputs[0].width() != cell.inputs[1].width())
                    return std::nullopt;
                bool dynamic = false;
                bool nonBinaryLeft = false;
                bool mismatch = false;
                for (std::uint32_t bit = 0; bit < cell.inputs[1].width(); ++bit) {
                    if (cancel_ && bit % 256 == 0)
                        cancel_->checkpoint();
                    const auto right = operand(1, bit);
                    if (right && !isBinary(*right))
                        continue;
                    const auto left = operand(0, bit);
                    dynamic |= !left || !right;
                    if (left && !isBinary(*left))
                        nonBinaryLeft = true;
                    else if (left && right)
                        mismatch |= left != right;
                }
                // A significant explicit X/Z on the left can make the result
                // nonbinary. Only a right-side X/Z matches every input.
                if (nonBinaryLeft)
                    return !dynamic && !mismatch ? std::optional{Logic::X} : std::nullopt;
                if (mismatch)
                    return Logic::L0;
                return dynamic ? std::nullopt : std::optional{Logic::L1};
            }
            case CellKind::Not: return invert(operand(0, outputBit));
            case CellKind::ToTwoState:
                if (const auto read = castIndexedRead(d, scope))
                    return indexedValue(*read, true);
                if (const auto level = operand(0, outputBit))
                    return *level == Logic::L1 ? Logic::L1 : Logic::L0;
                return std::nullopt;
            case CellKind::LogicNot: return invert(reduce(cell.inputs[0], CellKind::Or));
            case CellKind::ReduceAnd: return reduce(cell.inputs[0], CellKind::And);
            case CellKind::ReduceOr: return reduce(cell.inputs[0], CellKind::Or);
            case CellKind::ReduceXor: return reduce(cell.inputs[0], CellKind::Xor);
            case CellKind::LogicAnd:
            case CellKind::LogicOr: {
                const auto gate = kind == CellKind::LogicAnd ? CellKind::And : CellKind::Or;
                const auto level = blockingLevel(gate);
                const auto a = reduce(cell.inputs[0], CellKind::Or);
                if (a == level)
                    return level;
                const auto b = reduce(cell.inputs[1], CellKind::Or);
                if (b == level)
                    return level;
                return a && b ? std::optional(gateValue(gate, *a, *b)) : std::nullopt;
            }
            case CellKind::And:
            case CellKind::Or:
            case CellKind::Xor:
            case CellKind::Xnor: {
                const auto level = blockingLevel(kind);
                const auto a = operand(0, outputBit);
                if (level && a == level)
                    return level;
                const auto b = operand(1, outputBit);
                if (level && b == level)
                    return level;
                return a && b ? std::optional(gateValue(kind, *a, *b)) : std::nullopt;
            }
            case CellKind::Mux: {
                const auto select = operand(2, 0);
                if (select && isBinary(*select))
                    return operand(*select == Logic::L1 ? 1 : 0, outputBit);
                const auto low = operand(0, outputBit);
                if (probe.checkingClockedData && !low)
                    return std::nullopt;
                const auto high = operand(1, outputBit);
                if (low && low == high)
                    return low;
                return select && low && high ? std::optional(Logic::X) : std::nullopt;
            }
            case CellKind::DynSelect: return indexedValue(d, false);
            case CellKind::DynInsert:
                if (const auto source = proveIndexedWriteSource(cell, outputBit, readSelectorLevel,
                        [&](const SigSpec& signal, std::uint32_t bit) {
                            const auto base = selectorSource(d.bit.inst, signal, bit, probe, depth + 1);
                            retryable |= probe.indexed.retryable;
                            return base;
                        },
                        cancel_))
                    return operand(source->input, source->bit);
                return std::nullopt;
            default: return std::nullopt;
        }
    };
    const auto known = evaluateDriver();
    probe.active.erase(d.bit);
    // A blocking level can prove a value despite a cycle in another input.
    // A failed lookup cut by a cycle or the depth limit can change in a later lookup.
    if (known || (complete && !retryable)) {
        memo.emplace(d.bit, known);
        if (known)
            ++probe.revision;
    }
    else {
        // Share an incomplete search only within this probe. A shallower
        // visit or a newly proven level can still complete the proof.
        failed.insert_or_assign(d.bit, Probe::FailedVisit{revision, depth, complete});
    }
    return {known, known.has_value() || complete, !known && retryable};
}

} // namespace opencdc::graph
