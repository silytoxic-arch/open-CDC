#include "ir/BodyEditor.h"
#include <unordered_map>
#include <unordered_set>
#include <functional>

#include "ir/ConstFold.h"
#include "ir/Dump.h"

#include <algorithm>
#include <tuple>

namespace opencdc::ir {

namespace {

void appendKey(std::string& key, const SigSpec& s) {
    for (const auto& c : s.chunks()) {
        if (c.isConst())
            key += c.constant.toString();
        else
            key += "n" + std::to_string(c.net.value) + "." + std::to_string(c.offset) + "." + std::to_string(c.width);
        key += ',';
    }
    key += '|';
}

} // namespace

SigSpec BodyEditor::passThroughMuxBits(const SigSpec& s) const {
    // Bits of a multiplexer output whose data inputs agree on that bit (a
    // record field neither branch changes) are that input bit: the select
    // does not matter for them. Cells are simplified as they are emitted, so
    // one level of lookup sees through a whole if/elsif chain.
    bool any = false;
    for (const auto& ch : s.chunks())
        if (!ch.isConst() && ch.width <= 4096)
            if (const Cell* d = driverOf(ch.net); d && d->kind == CellKind::Mux)
                any = true;
    if (!any)
        return s;
    SigSpec out;
    for (const auto& ch : s.chunks()) {
        const Cell* d = ch.isConst() || ch.width > 4096 ? nullptr : driverOf(ch.net);
        if (!d || d->kind != CellKind::Mux || d->inputs.size() != 3 || d->inputs[0].width() != d->width ||
            d->inputs[1].width() != d->width) {
            out.append(ch);
            continue;
        }
        for (std::uint32_t b = 0; b < ch.width; ++b) {
            const std::uint32_t off = ch.offset + b;
            const SigSpec a = d->inputs[0].bit(off);
            if (a == d->inputs[1].bit(off))
                out.append(a);
            else
                out.append(SigSpec::net(ch.net, 1, off));
        }
    }
    return out;
}

SigSpec BodyEditor::emit(Cell c) {
    if (c.width == 0)
        return {};
    for (auto& in : c.inputs)
        in = passThroughMuxBits(in);
    if (auto simplified = simplifyCell(c))
        return simplified->resized(c.width, false);
    // Structural hashing: an identical cell already exists -> reuse its output.
    std::string key = std::to_string(static_cast<int>(c.kind)) + ":" + std::to_string(c.width) + ":" +
                      (c.isSigned ? "s" : "u") + ":" + std::to_string(c.elemWidth) + ":" +
                      std::to_string(c.rangeLeft) + ":" + std::to_string(c.rangeRight) + ":";
    if (c.kind == CellKind::DynSelect)
        key += std::to_string(c.indexAdjustment) + (c.padPartialRead ? ":pad:" : ":full:") +
               std::to_string(static_cast<unsigned>(c.indexedReadFill)) + ":";
    if (c.kind == CellKind::DynInsert) {
        key += std::to_string(c.indexAdjustment) + (c.clipPartialWrite ? ":clip:" : ":full:");
        key += c.ignoreNonBinaryWriteIndex ? "ignore_xz:" : "unknown_xz:";
    }
    for (const auto& in : c.inputs)
        appendKey(key, in);
    if (auto it = cellCache_.find(key); it != cellCache_.end())
        return it->second;
    SigSpec out = body_.addCell(std::move(c));
    driverCell_[body_.cells.back().output.value] = body_.cells.size() - 1;
    cellCache_.emplace(std::move(key), out);
    return out;
}

SigSpec BodyEditor::cell(CellKind kind, std::vector<SigSpec> inputs, std::uint32_t width, const SourceLocation& origin,
                         bool isSigned) {
    Cell c;
    c.kind = kind;
    c.inputs = std::move(inputs);
    c.width = width;
    c.isSigned = isSigned;
    c.origin = origin;
    return emit(std::move(c));
}

SigSpec BodyEditor::toBool(const SigSpec& s, const SourceLocation& origin) {
    if (s.width() == 1)
        return s;
    if (s.width() == 0)
        return SigSpec::constant(0, 1);
    return cell(CellKind::ReduceOr, {s}, 1, origin);
}

SigSpec BodyEditor::addUnique(Cell c) {
    if (c.width == 0)
        return {};
    SigSpec out = body_.addCell(std::move(c));
    driverCell_[body_.cells.back().output.value] = body_.cells.size() - 1;
    return out;
}

const Cell* BodyEditor::driverOf(NetId net) const {
    auto it = driverCell_.find(net.value);
    return it == driverCell_.end() ? nullptr : &body_.cells[it->second];
}

bool BodyEditor::alwaysTrue(const SigSpec& cond, unsigned maxLeaves) const {
    if (cond.width() != 1)
        return false;
    if (auto k = cond.asConst())
        return k->isFullyDefined() && !k->isZero();
    // leaves: bits of nets that no cell drives, reached through the cell cones
    std::vector<std::pair<std::uint32_t, std::uint32_t>> leaves; // (net, bit)
    std::unordered_set<std::uint32_t> seenNets;
    std::size_t visited = 0;
    bool ok = true;
    std::function<void(const SigSpec&)> collect = [&](const SigSpec& sig) {
        for (const auto& c : sig.chunks()) {
            if (!ok || c.isConst())
                continue;
            if (const Cell* cell = driverOf(c.net)) {
                if (!seenNets.insert(c.net.value).second)
                    continue;
                if (++visited > 4096) {
                    ok = false;
                    return;
                }
                for (const auto& in : cell->inputs)
                    collect(in);
                continue;
            }
            for (std::uint32_t b = c.offset; b < c.offset + c.width; ++b)
                if (std::ranges::find(leaves, std::pair{c.net.value, b}) == leaves.end()) {
                    leaves.emplace_back(c.net.value, b);
                    if (leaves.size() > maxLeaves) {
                        ok = false;
                        return;
                    }
                }
        }
    };
    collect(cond);
    if (!ok)
        return false;
    for (std::uint64_t m = 0; m < (std::uint64_t{1} << leaves.size()); ++m) {
        std::unordered_map<std::uint32_t, ConstBits> cache; // net -> value of a cell output
        std::function<std::optional<ConstBits>(const SigSpec&)> eval =
            [&](const SigSpec& sig) -> std::optional<ConstBits> {
            ConstBits out;
            for (const auto& c : sig.chunks()) {
                if (c.isConst()) {
                    out.append(c.constant);
                    continue;
                }
                if (const Cell* cell = driverOf(c.net)) {
                    auto it = cache.find(c.net.value);
                    if (it == cache.end()) {
                        Cell copy = *cell;
                        for (auto& in : copy.inputs) {
                            auto v = eval(in);
                            if (!v)
                                return std::nullopt;
                            in = SigSpec::constant(std::move(*v));
                        }
                        auto r = simplifyCell(copy);
                        if (!r)
                            return std::nullopt;
                        auto rc = r->asConst();
                        if (!rc)
                            return std::nullopt;
                        it = cache.emplace(c.net.value, std::move(*rc)).first;
                    }
                    out.append(it->second.extract(c.offset, c.width));
                    continue;
                }
                for (std::uint32_t b = c.offset; b < c.offset + c.width; ++b) {
                    const auto pos = static_cast<std::size_t>(
                        std::ranges::find(leaves, std::pair{c.net.value, b}) - leaves.begin());
                    if (pos >= leaves.size())
                        return std::nullopt;
                    out.append(ConstBits(1, ((m >> pos) & 1U) ? Logic::L1 : Logic::L0));
                }
            }
            return out;
        };
        const auto v = eval(cond);
        if (!v || !v->isFullyDefined() || v->isZero())
            return false;
    }
    return true;
}

void BodyEditor::addLatch(Latch l, bool unintended) {
    body_.latches.push_back(std::move(l));
    latchUnintended_.push_back(unintended);
}

void BodyEditor::finish(DiagnosticSink& sink, const std::function<void(const std::vector<std::uint32_t>&)>& onRemap,
                        bool deferDriverChecks) {
    for (auto& c : body_.connections)
        c.rhs = passThroughMuxBits(c.rhs);
    for (auto& r : body_.registers) {
        r.d = passThroughMuxBits(r.d);
        if (r.enable)
            r.enable = passThroughMuxBits(*r.enable);
    }
    for (auto& l : body_.latches)
        l.d = passThroughMuxBits(l.d);
    pruneDeadStorage(sink);
    removeDeadCells(onRemap);
    dropOverriddenZ();
    classifyDrivenInputs(sink);
    if (!deferDriverChecks)
        checkMultipleDrivers(sink);
}

void BodyEditor::finishDriverChecks(DiagnosticSink& sink) {
    dropOverriddenZ();
    classifyDrivenInputs(sink);
    checkMultipleDrivers(sink);
}

namespace {

/// `x == 1'b0`, `x != 0`, `x == 1` ... where x is a 1-bit signal (possibly
/// zero-extended to the width of the constant). Returns x and whether the
/// comparison is true when x is 1.
std::optional<std::pair<SigSpec, bool>> compareWithBit(const Cell& c) {
    if ((c.kind != CellKind::Eq && c.kind != CellKind::Ne) || c.inputs.size() != 2 || c.width != 1)
        return std::nullopt;
    for (std::size_t side = 0; side < 2; ++side) {
        const SigSpec& sig = c.inputs[side];
        const SigSpec& other = c.inputs[1 - side];
        const auto k = other.asConst();
        if (!k || !k->isFullyDefined() || sig.width() != other.width() || sig.width() == 0)
            continue;
        const SigSpec bit0 = sig.bit(0);
        if (bit0.isFullyConst())
            continue;
        if (sig.width() > 1) {
            const auto upper = sig.extract(1, sig.width() - 1).asConst();
            if (!upper || !upper->isZero() || !k->extract(1, k->width() - 1).isZero())
                continue;
        }
        const bool one = (*k)[0] == Logic::L1;
        return std::make_pair(bit0, c.kind == CellKind::Eq ? one : !one);
    }
    return std::nullopt;
}

} // namespace

void addAsyncWriteMask(std::vector<std::uint32_t>& signature, std::uint32_t flag,
                       const std::vector<bool>& written, const SigSpec& target, const SigSpec& value) {
    const auto limit = std::min({signature.size(), written.size(),
                                 std::size_t{target.width()}, std::size_t{value.width()}});
    std::size_t pos = 0, targetChunk = 0, valueChunk = 0;
    std::uint32_t targetOffset = 0, valueOffset = 0;
    while (pos < limit) {
        const auto& q = target.chunks()[targetChunk];
        const auto& d = value.chunks()[valueChunk];
        const auto end = std::min(limit, pos + std::min(q.width - targetOffset, d.width - valueOffset));
        if (q.isConst() || q.net != d.net || q.offset + targetOffset != d.offset + valueOffset)
            for (std::size_t bit = pos; bit < end; ++bit)
                if (written[bit])
                    signature[bit] |= flag;
        const auto length = static_cast<std::uint32_t>(end - pos);
        targetOffset += length;
        valueOffset += length;
        if (targetOffset == q.width) {
            ++targetChunk;
            targetOffset = 0;
        }
        if (valueOffset == d.width) {
            ++valueChunk;
            valueOffset = 0;
        }
        pos = end;
    }
}

void BodyEditor::extractControls(Register& r, const SourceLocation& l, const SigSpec& clockWritePermit) {
    // Recognizes D = Mux(S, A, B) structures created by if/else:
    //   sync reset:  if (srst) q <= CONST; else q <= ...   (outermost)
    //   enable:      if (en) q <= d;                       (other branch holds q)
    auto asMux = [&](const SigSpec& d) -> std::optional<std::tuple<SigSpec, SigSpec, SigSpec>> {
        if (d.chunks().size() != 1 || d.chunks()[0].isConst())
            return std::nullopt;
        const auto& ch = d.chunks()[0];
        auto it = driverCell_.find(ch.net.value);
        if (it == driverCell_.end())
            return std::nullopt;
        const Cell& c = body_.cells[it->second];
        if (c.kind != CellKind::Mux)
            return std::nullopt;
        return std::make_tuple(c.inputs[0].extract(ch.offset, ch.width), c.inputs[1].extract(ch.offset, ch.width),
                               c.inputs[2]);
    };

    // Strips 1-bit inverters (~x, !x). Returns the underlying signal and
    // whether the original is active high.
    auto stripInverters = [&](SigSpec sig) {
        bool activeHigh = true;
        for (int i = 0; i < 4 && sig.width() == 1 && sig.chunks().size() == 1 && !sig.chunks()[0].isConst(); ++i) {
            auto it = driverCell_.find(sig.chunks()[0].net.value);
            if (it == driverCell_.end())
                break;
            const Cell& c = body_.cells[it->second];
            if ((c.kind == CellKind::Not || c.kind == CellKind::LogicNot) && c.inputs[0].width() == 1) {
                sig = c.inputs[0];
                activeHigh = !activeHigh;
                continue;
            }
            // rst == 1'b0, rst != 0, rst == 1 ... (operands may be widened)
            if (auto cmp = compareWithBit(c)) {
                sig = cmp->first;
                if (!cmp->second)
                    activeHigh = !activeHigh;
                continue;
            }
            break;
        }
        return std::make_pair(sig, activeHigh);
    };
    auto isNamedSignal = [&](const SigSpec& sig) {
        return sig.width() == 1 && sig.chunks().size() == 1 && !sig.chunks()[0].isConst() &&
               body_.net(sig.chunks()[0].net).kind != NetKind::Temp;
    };

    for (int guard = 0; guard < 8; ++guard) {
        auto m = asMux(r.d);
        if (!m)
            break;
        auto& [A, B, S] = *m;
        // A synchronous reset is a *named* signal (optionally inverted) that
        // forces a constant; a constant selected by decoded logic (case items,
        // comparisons) is ordinary data and must stay in D.
        const auto [base, high] = stripInverters(S);
        if (!r.enable && !r.syncReset && isNamedSignal(base)) {
            if (B.isFullyConst() && A != r.q) {
                r.syncReset = ResetSpec{base, high, B};
                r.d = A;
                continue;
            }
            if (A.isFullyConst() && B != r.q) {
                r.syncReset = ResetSpec{base, !high, A};
                r.d = B;
                continue;
            }
        }
        if (!r.enable) {
            if (A == r.q) {
                r.enable = S;
                r.d = B;
                continue;
            }
            if (B == r.q) {
                r.enable = cell(CellKind::Not, {S}, 1, l);
                r.d = A;
                continue;
            }
        }
        break;
    }
    if (!clockWritePermit.empty()) {
        r.enable = r.enable ? cell(CellKind::And, {clockWritePermit, *r.enable}, 1, l) : clockWritePermit;
        if (r.syncReset) {
            auto& reset = *r.syncReset;
            const auto active = reset.activeHigh ? reset.signal : cell(CellKind::Not, {reset.signal}, 1, l);
            reset.signal = cell(CellKind::And, {clockWritePermit, active}, 1, l);
            reset.activeHigh = true;
        }
    }
}

void BodyEditor::pruneDeadStorage(DiagnosticSink& sink) {
    // Registers and latches whose output cannot reach anything observable
    // (ports, continuous assignments, child inputs, or other live storage)
    // are not hardware: temporaries of always blocks, loop indices, unused
    // state. Synthesis removes them; so do we. Liveness is propagated
    // backwards through combinational cells (a storage element feeding only
    // its own hold multiplexer stays dead).
    const std::size_t nNets = body_.nets.size();
    std::vector<std::int64_t> cellOf(nNets, -1);
    for (std::size_t i = 0; i < body_.cells.size(); ++i)
        cellOf[body_.cells[i].output.index()] = static_cast<std::int64_t>(i);

    std::unordered_set<NetId> inferredDefaults;
    if (std::ranges::any_of(body_.cells, [](const Cell& c) { return c.kind == CellKind::CaseInferredDefault; })) {
        std::unordered_set<NetId> otherDrivers;
        auto noteDrivers = [&](const SigSpec& signal) {
            for (const auto& chunk : signal.chunks())
                if (!chunk.isConst())
                    otherDrivers.insert(chunk.net);
        };
        for (const auto& conn : body_.connections)
            noteDrivers(conn.lhs);
        for (const auto& latch : body_.latches)
            noteDrivers(latch.q);
        for (const auto& child : body_.children)
            for (const auto& port : child.ports)
                if (port.dir != PortDir::In)
                    noteDrivers(port.actual);
        std::unordered_set<NetId> registers;
        for (const auto& reg : body_.registers) {
            if (reg.q.chunks().size() != 1 || reg.q.chunks().front().isConst())
                continue;
            const auto& chunk = reg.q.chunks().front();
            const auto& net = body_.net(chunk.net);
            if (chunk.offset == 0 && chunk.width == net.width && net.dir == PortDir::None &&
                !otherDrivers.contains(chunk.net))
                registers.insert(chunk.net);
        }
        std::function<bool(const SigSpec&, unsigned)> hasNoFixedNonBinary;
        hasNoFixedNonBinary = [&](const SigSpec& signal, unsigned depth) {
            if (depth == 0 || signal.empty())
                return false;
            for (const auto& chunk : signal.chunks()) {
                if (chunk.isConst()) {
                    if (!chunk.constant.isFullyDefined())
                        return false;
                }
                else if (!registers.contains(chunk.net)) {
                    const auto* driver = driverOf(chunk.net);
                    if (!driver || otherDrivers.contains(chunk.net) ||
                        (driver->kind != CellKind::Not && driver->kind != CellKind::LogicNot &&
                         driver->kind != CellKind::And && driver->kind != CellKind::Or &&
                         driver->kind != CellKind::LogicAnd && driver->kind != CellKind::LogicOr) ||
                        !std::ranges::all_of(driver->inputs, [&](const SigSpec& input) {
                            return hasNoFixedNonBinary(input, depth - 1);
                        }))
                        return false;
                }
            }
            return true;
        };
        // The graph can prove only binary constants for local registers.
        // Their unresolved runtime values keep the binary coverage assumption,
        // so an inferred default controlled only by these values cannot
        // expose the old value of a procedural temporary.
        for (const auto& c : body_.cells)
            if (c.kind == CellKind::CaseInferredDefault && hasNoFixedNonBinary(c.inputs[1], 8))
                inferredDefaults.insert(c.output);
    }

    std::vector<std::vector<bool>> reached(nNets);
    std::vector<bool> cellDone(body_.cells.size(), false);
    std::vector<SigSpec> work;
    auto visit = [&](const SigSpec& sig) { work.push_back(sig); };
    auto drain = [&] {
        while (!work.empty()) {
            SigSpec sig = std::move(work.back());
            work.pop_back();
            for (const auto& c : sig.chunks()) {
                if (c.isConst())
                    continue;
                auto& m = reached[c.net.index()];
                if (m.empty())
                    m.resize(body_.nets[c.net.index()].width, false);
                for (std::uint32_t i = c.offset; i < c.offset + c.width && i < m.size(); ++i)
                    m[i] = true;
                const auto ci = cellOf[c.net.index()];
                if (ci >= 0 && !cellDone[static_cast<std::size_t>(ci)]) {
                    cellDone[static_cast<std::size_t>(ci)] = true;
                    const auto& cell = body_.cells[static_cast<std::size_t>(ci)];
                    if (cell.kind == CellKind::Mux && cell.inputs[2].chunks().size() == 1 &&
                        inferredDefaults.contains(cell.inputs[2].chunks().front().net)) {
                        work.push_back(cell.inputs[1]);
                        // Keep the select's producers live, including the
                        // register values used by the coverage proof.
                        work.push_back(cell.inputs[2]);
                    }
                    else {
                        for (const auto& in : cell.inputs)
                            work.push_back(in);
                    }
                }
            }
        }
    };
    auto isReached = [&](const SigSpec& q) {
        for (const auto& c : q.chunks()) {
            if (c.isConst())
                continue;
            if (body_.nets[c.net.index()].dir != PortDir::None)
                return true;
            const auto& m = reached[c.net.index()];
            for (std::uint32_t i = c.offset; i < c.offset + c.width && i < m.size(); ++i)
                if (m[i])
                    return true;
        }
        return false;
    };

    for (const auto& c : body_.connections)
        visit(c.rhs);
    for (const auto& ch : body_.children)
        for (const auto& p : ch.ports)
            if (p.dir != PortDir::Out)
                visit(p.actual);
    drain();

    std::vector<bool> regLive(body_.registers.size(), false);
    std::vector<bool> latchLive(body_.latches.size(), false);
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t i = 0; i < body_.registers.size(); ++i) {
            const auto& r = body_.registers[i];
            if (regLive[i] || !isReached(r.q))
                continue;
            regLive[i] = changed = true;
            visit(r.d);
            visit(r.clock.signal);
            for (const auto& a : r.asyncResets) {
                visit(a.signal);
                visit(a.value);
                visit(a.qualifiedSignal);
            }
            if (r.syncReset) {
                visit(r.syncReset->signal);
                visit(r.syncReset->value);
            }
            if (r.enable)
                visit(*r.enable);
        }
        for (std::size_t i = 0; i < body_.latches.size(); ++i) {
            if (latchLive[i] || !isReached(body_.latches[i].q))
                continue;
            latchLive[i] = changed = true;
            visit(body_.latches[i].d);
        }
        drain();
    }

    std::size_t removedRegs = 0;
    std::size_t removedLatches = 0;
    std::vector<Register> regs;
    for (std::size_t i = 0; i < body_.registers.size(); ++i) {
        if (regLive[i])
            regs.push_back(std::move(body_.registers[i]));
        else
            ++removedRegs;
    }
    std::vector<Latch> latches;
    std::vector<bool> flags;
    for (std::size_t i = 0; i < body_.latches.size(); ++i) {
        if (latchLive[i]) {
            latches.push_back(std::move(body_.latches[i]));
            flags.push_back(i < latchUnintended_.size() && latchUnintended_[i]);
        }
        else {
            ++removedLatches;
        }
    }
    body_.registers = std::move(regs);
    body_.latches = std::move(latches);
    latchUnintended_ = std::move(flags);

    if (removedRegs + removedLatches > 0) {
        sink.report({"IR-DEAD-STORAGE", Severity::Info,
                       "module '" + body_.name + "': removed " + std::to_string(removedRegs) + " register(s) and " +
                           std::to_string(removedLatches) + " latch(es) whose outputs are never read",
                       body_.loc, {}});
    }
    for (std::size_t i = 0; i < body_.latches.size(); ++i) {
        if (i < latchUnintended_.size() && latchUnintended_[i]) {
            sink.report({"IR-LATCH-INFERRED", Severity::Warning,
                           "latch inferred for '" + formatSig(body_, body_.latches[i].q) + "' in module '" + body_.name +
                               "': not assigned on every path of a combinational " + processWord_ + "",
                           body_.latches[i].origin, {}});
        }
    }
}

void BodyEditor::removeDeadCells(const std::function<void(const std::vector<std::uint32_t>&)>& onRemap) {
    // Live cells are those reachable (backwards) from anything observable:
    // connections, registers, latches and child port bindings.
    const std::size_t nNets = body_.nets.size();
    std::vector<std::int64_t> cellOf(nNets, -1);
    for (std::size_t i = 0; i < body_.cells.size(); ++i)
        cellOf[body_.cells[i].output.index()] = static_cast<std::int64_t>(i);

    std::vector<bool> live(body_.cells.size(), false);
    std::vector<std::size_t> work;
    auto use = [&](const SigSpec& s) {
        for (const auto& c : s.chunks()) {
            if (c.isConst())
                continue;
            const auto ci = cellOf[c.net.index()];
            if (ci >= 0 && !live[static_cast<std::size_t>(ci)]) {
                live[static_cast<std::size_t>(ci)] = true;
                work.push_back(static_cast<std::size_t>(ci));
            }
        }
    };
    for (const auto& c : body_.connections) {
        use(c.lhs);
        use(c.rhs);
    }
    for (const auto& r : body_.registers) {
        use(r.d);
        use(r.clock.signal);
        for (const auto& a : r.asyncResets) {
            use(a.signal);
            use(a.value);
            use(a.qualifiedSignal);
        }
        if (r.syncReset) {
            use(r.syncReset->signal);
            use(r.syncReset->value);
        }
        if (r.enable)
            use(*r.enable);
    }
    for (const auto& l : body_.latches)
        use(l.d);
    for (const auto& ch : body_.children)
        for (const auto& p : ch.ports)
            use(p.actual);
    while (!work.empty()) {
        const auto ci = work.back();
        work.pop_back();
        for (const auto& in : body_.cells[ci].inputs)
            use(in);
    }
    if (std::ranges::all_of(live, [](bool b) { return b; }))
        return;

    // Compact: drop dead cells and their temp nets, renumber everything.
    std::vector<bool> keepNet(nNets, true);
    for (std::size_t i = 0; i < body_.cells.size(); ++i)
        if (!live[i])
            keepNet[body_.cells[i].output.index()] = false;
    std::vector<std::uint32_t> remap(nNets, 0);
    std::vector<Net> nets;
    for (std::size_t i = 0; i < nNets; ++i) {
        if (!keepNet[i])
            continue;
        remap[i] = static_cast<std::uint32_t>(nets.size());
        nets.push_back(std::move(body_.nets[i]));
    }
    auto fix = [&](SigSpec& s) {
        SigSpec out;
        for (auto c : s.chunks()) {
            if (!c.isConst())
                c.net = NetId{remap[c.net.index()]};
            out.append(c);
        }
        s = std::move(out);
    };
    std::vector<Cell> cells;
    for (std::size_t i = 0; i < body_.cells.size(); ++i) {
        if (!live[i])
            continue;
        Cell c = std::move(body_.cells[i]);
        for (auto& in : c.inputs)
            fix(in);
        c.output = NetId{remap[c.output.index()]};
        cells.push_back(std::move(c));
    }
    for (auto& c : body_.connections) {
        fix(c.lhs);
        fix(c.rhs);
    }
    for (auto& r : body_.registers) {
        fix(r.q);
        fix(r.d);
        fix(r.clock.signal);
        for (auto& a : r.asyncResets) {
            fix(a.signal);
            fix(a.value);
            fix(a.qualifiedSignal);
        }
        if (r.syncReset) {
            fix(r.syncReset->signal);
            fix(r.syncReset->value);
        }
        if (r.enable)
            fix(*r.enable);
    }
    for (auto& l : body_.latches) {
        fix(l.q);
        fix(l.d);
    }
    for (auto& ch : body_.children)
        for (auto& p : ch.ports)
            fix(p.actual);
    for (auto& p : body_.ports)
        p.net = NetId{remap[p.net.index()]};
    onRemap(remap);
    body_.nets = std::move(nets);
    body_.cells = std::move(cells);
    driverCell_.clear();
    cellCache_.clear();
}

void BodyEditor::dropOverriddenZ() {
    // `assign {SDRAM_A, ...} = 'Z;` next to an instance output that drives the same
    // bits (ao486_MiSTer emu): a high-impedance driver gives way to any other driver,
    // as synthesis resolves it, so those bits of the assignment are dropped
    auto isZ = [](const SigSpec& b) {
        const auto& ch = b.chunks();
        return ch.size() == 1 && ch[0].isConst() && ch[0].constant[0] == Logic::Z;
    };
    auto hasZ = [](const Connection& c) {
        if (c.kind != ConnKind::Assign || c.lhs.width() != c.rhs.width())
            return false;
        for (const auto& ch : c.rhs.chunks())
            if (ch.isConst() && std::ranges::find(ch.constant.bits(), Logic::Z) != ch.constant.bits().end())
                return true;
        return false;
    };
    auto zBit = [&](const Connection& c, std::uint32_t i) { return isZ(c.rhs.bit(i)); };
    std::vector<std::vector<bool>> driven(body_.nets.size());
    auto mark = [&](const SigSpec& s) {
        for (const auto& c : s.chunks()) {
            if (c.isConst())
                continue;
            auto& d = driven[c.net.index()];
            if (d.size() < c.offset + c.width)
                d.resize(c.offset + c.width, false);
            for (std::uint32_t k = 0; k < c.width; ++k)
                d[c.offset + k] = true;
        }
    };
    bool anyZ = false;
    for (const auto& c : body_.connections) {
        if (!hasZ(c)) {
            mark(c.lhs);
            continue;
        }
        anyZ = true;
        for (std::uint32_t i = 0; i < c.lhs.width(); ++i)
            if (!zBit(c, i))
                mark(c.lhs.bit(i));
    }
    if (!anyZ)
        return;
    for (const auto& p : body_.ports)
        if (p.dir == PortDir::In)
            mark(body_.netSig(p.net));
    for (const auto& r : body_.registers)
        mark(r.q);
    for (const auto& l : body_.latches)
        mark(l.q);
    for (const auto& ch : body_.children)
        for (const auto& p : ch.ports)
            if (p.dir == PortDir::Out)
                mark(p.actual);
    auto isDriven = [&](const SigSpec& b) {
        const auto& ch = b.chunks();
        if (ch.size() != 1 || ch[0].isConst())
            return false;
        const auto& d = driven[ch[0].net.index()];
        return ch[0].offset < d.size() && d[ch[0].offset];
    };
    std::vector<Connection> kept;
    kept.reserve(body_.connections.size());
    for (auto& c : body_.connections) {
        if (!hasZ(c)) {
            kept.push_back(std::move(c));
            continue;
        }
        bool drop = false;
        for (std::uint32_t i = 0; i < c.lhs.width() && !drop; ++i)
            drop = zBit(c, i) && isDriven(c.lhs.bit(i));
        if (!drop) {
            kept.push_back(std::move(c));
            continue;
        }
        Connection n = c;
        n.lhs = SigSpec{};
        n.rhs = SigSpec{};
        for (std::uint32_t i = 0; i < c.lhs.width(); ++i)
            if (!(zBit(c, i) && isDriven(c.lhs.bit(i)))) {
                n.lhs.append(c.lhs.bit(i));
                n.rhs.append(c.rhs.bit(i));
            }
        if (n.lhs.width() > 0)
            kept.push_back(std::move(n));
    }
    body_.connections = std::move(kept);
}

void BodyEditor::classifyDrivenInputs(DiagnosticSink& sink) {
    // an input port that the module drives itself on every bit (no2ice40 ice40_spi_wb.v: the
    // SB_IO's D_IN_0 drives the input port sio_mosi_i, which instances leave unconnected, as
    // yosys accepts it): the port is read as an output of the module (IR-INPUT-DRIVEN)
    std::vector<std::vector<bool>> inside(body_.nets.size());
    auto mark = [&](const SigSpec& s) {
        for (const auto& c : s.chunks())
            if (!c.isConst()) {
                auto& m = inside[c.net.index()];
                if (m.size() < body_.net(c.net).width)
                    m.resize(body_.net(c.net).width, false);
                for (std::uint32_t i = 0; i < c.width; ++i)
                    m[c.offset + i] = true;
            }
    };
    for (const auto& c : body_.connections)
        mark(c.lhs);
    for (const auto& r : body_.registers)
        mark(r.q);
    for (const auto& l : body_.latches)
        mark(l.q);
    for (const auto& ch : body_.children)
        for (const auto& pb : ch.ports)
            if (pb.dir == PortDir::Out)
                mark(pb.actual);
    for (auto& p : body_.ports) {
        if (p.dir != PortDir::In)
            continue;
        const auto& m = inside[p.net.index()];
        const auto w = body_.net(p.net).width;
        if (w == 0 || m.size() < w || !std::all_of(m.begin(), m.begin() + w, [](bool b) { return b; }))
            continue;
        p.dir = PortDir::Out;
        sink.report({"IR-INPUT-DRIVEN", Severity::Warning,
                     "input port '" + p.name + "' of module '" + body_.name +
                         "' is driven inside the module: read as an output (a value connected to it from outside "
                         "is not analyzed)",
                     body_.net(p.net).loc, {}});
    }
}

void BodyEditor::checkMultipleDrivers(DiagnosticSink& sink) {
    struct Drv {
        std::uint32_t lo;
        std::uint32_t hi;
        std::string what;
        const Connection* conn = nullptr; ///< continuous assignment (compared bit by bit)
    };
    std::vector<std::vector<Drv>> drivers(body_.nets.size());
    auto add = [&](const SigSpec& s, const std::string& what, const Connection* conn = nullptr) {
        for (const auto& c : s.chunks())
            if (!c.isConst())
                drivers[c.net.index()].push_back({c.offset, c.offset + c.width, what, conn});
    };
    // the same continuous assignment written twice (same target, same
    // source) is one driver: LiteX emits such duplicates
    auto identical = [](const Drv& a, const Drv& b) {
        return a.conn && b.conn && a.conn->kind == ConnKind::Assign && b.conn->kind == ConnKind::Assign &&
               a.conn->lhs == b.conn->lhs && a.conn->rhs == b.conn->rhs;
    };
    // the source of bit `bit` of net `net` in a connection
    auto sourceOf = [](const Connection& c, NetId net, std::uint32_t bit) -> std::optional<SigSpec> {
        std::uint32_t pos = 0;
        for (const auto& ch : c.lhs.chunks()) {
            if (!ch.isConst() && ch.net == net && bit >= ch.offset && bit < ch.offset + ch.width)
                return pos + (bit - ch.offset) < c.rhs.width() ? std::optional<SigSpec>(c.rhs.bit(pos + bit - ch.offset))
                                                               : std::nullopt;
            pos += ch.width;
        }
        return std::nullopt;
    };
    // a continuous assignment and a process (or two of them) that give the overlapping
    // bits the same source (Atari800_MiSTer address_decoder.vhdl: SDRAM_WRITE_EN <=
    // write_enable_next both concurrently and in a process): one driver, as Quartus
    // reads it, with a warning
    auto sameSource = [&](const Drv& a, const Drv& b, NetId net) {
        if (!a.conn || !b.conn)
            return false;
        for (std::uint32_t bit = std::max(a.lo, b.lo); bit < std::min(a.hi, b.hi); ++bit) {
            const auto x = sourceOf(*a.conn, net, bit);
            const auto y = sourceOf(*b.conn, net, bit);
            if (!x || !y || *x != *y)
                return false;
        }
        return true;
    };
    for (const auto& p : body_.ports)
        if (p.dir == PortDir::In)
            add(body_.netSig(p.net), "input port");
    for (const auto& c : body_.connections)
        add(c.lhs, (c.kind == ConnKind::Process ? processWord_ + " at " : std::string("assignment at ")) + toString(c.origin),
            &c);
    for (const auto& r : body_.registers)
        add(r.q, processWord_ + " at " + toString(r.origin));
    for (const auto& l : body_.latches)
        add(l.q, processWord_ + " at " + toString(l.origin));
    for (const auto& ch : body_.children)
        for (const auto& p : ch.ports)
            if (p.dir == PortDir::Out)
                add(p.actual, "output port ." + p.port + " of " + ch.name);

    for (std::size_t n = 0; n < drivers.size(); ++n) {
        auto& ds = drivers[n];
        if (ds.size() < 2 || body_.nets[n].resolvedDrivers)
            continue;
        std::ranges::sort(ds, {}, &Drv::lo);
        bool warned = false;
        for (std::size_t i = 0; i + 1 < ds.size(); ++i) {
            for (std::size_t j = i + 1; j < ds.size() && ds[j].lo < ds[i].hi; ++j) {
                // Several assignments from the same procedural block are one driver.
                if (ds[i].what == ds[j].what || identical(ds[i], ds[j]))
                    continue;
                if (sameSource(ds[i], ds[j], NetId{static_cast<std::uint32_t>(n)})) {
                    if (!warned) {
                        const auto& net = body_.nets[n];
                        sink.report({"IR-SAME-DRIVERS", Severity::Warning,
                                     "'" + net.name + "' bit [" + std::to_string(net.indexOf(std::max(ds[i].lo, ds[j].lo))) +
                                         "] in module '" + body_.name + "' is driven twice with the same value: " +
                                         ds[i].what + " and " + ds[j].what + "; analyzed as one driver",
                                     net.loc, {}});
                        warned = true;
                    }
                    continue;
                }
                const auto& net = body_.nets[n];
                const std::uint32_t bit = ds[j].lo;
                sink.report({"IR-MULTIDRIVER", Severity::Error,
                               "'" + net.name + "' bit [" + std::to_string(net.indexOf(bit)) + "] in module '" +
                                   body_.name + "' has multiple drivers: " + ds[i].what + " and " + ds[j].what,
                               net.loc, {}});
                goto nextNet; // one diagnostic per net is enough
            }
        }
    nextNet:;
    }
}

} // namespace opencdc::ir
