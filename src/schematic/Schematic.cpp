#include "schematic/Schematic.h"

#include <algorithm>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <unordered_map>

namespace opencdc::schematic {

std::string_view pathStatusLabel(cdc::AnalysisStatus status) {
    switch (status) {
        case cdc::AnalysisStatus::Safe: return "Safe";
        case cdc::AnalysisStatus::NeedsReview: return "Needs review";
        case cdc::AnalysisStatus::PotentialRisk: return "Potential risk";
        case cdc::AnalysisStatus::Violation: return "Violation";
    }
    return {};
}

std::string_view pathEvidenceLabel(cdc::SyncStatus status) {
    switch (status) {
        case cdc::SyncStatus::NotSynchronized: return "Not synchronized";
        case cdc::SyncStatus::StructureRecognized: return "Structure recognized";
        case cdc::SyncStatus::NecessaryConditionsVerified: return "Necessary conditions verified";
        case cdc::SyncStatus::ProtocolUnverified: return "Protocol unverified";
    }
    return {};
}

std::string_view endpointLabel(const Node& node, const cdc::CdcPath* focus) {
    if (!focus)
        return {};
    if (node.kind == NodeKind::Output)
        return cdc::outputConnectionLabel(node.outputConnection);
    if (node.roles & kEquivalentControl)
        return "Same data";
    if (node.kind == NodeKind::Reader)
        return "Reader";
    const bool launch = (node.roles & kSource) && node.name == focus->srcName;
    const bool capture = (node.roles & kDestination) && node.name == focus->dstName;
    if (launch && capture)
        return "Launch / Capture";
    if (launch)
        return "Launch";
    if (capture)
        return "Capture";
    if (node.roles & kQualifierState)
        return "Control FF";
    if (node.roles & kQualifier)
        return "Qualifier";
    return {};
}

std::string outputStageLabel(std::size_t stages) {
    return "after " + std::to_string(stages) + (stages == 1 ? " stage" : " stages");
}

std::string internalReaderSummary(const cdc::InternalResetReaders& readers) {
    return "Internal reader examples (selected reset bit chain): " + std::to_string(readers.examples.size()) +
           (readers.omitted ? "; additional readers not shown" : "");
}

std::string equivalentControlSummary(const cdc::InternalResetReaders& readers) {
    const auto count = std::ranges::count(readers.examples, true, &cdc::InternalResetReader::equivalentDataSample);
    if (count == 0)
        return {};
    return std::to_string(count) + (count == 1 ? " equivalent control: " : " equivalent controls: ") +
           "SRST = D; no additional sampling stage";
}

std::string resetRecognitionSummary(const cdc::ChainRecognitionLimit& limit) {
    return "Recognition limit: " + std::to_string(limit.stages) + " reset stages; next " + limit.nextStage + " not checked";
}

std::string dataRecognitionSummary(const cdc::ChainRecognitionLimit& limit) {
    return "Recognition limit: " + std::to_string(limit.stages) + " data stages; next " + limit.nextStage + " not checked";
}

using namespace opencdc::cdc;

namespace {

/// Register name without a trailing bit select ("top.s[1]" -> "top.s").
std::string_view withoutBit(std::string_view name) {
    if (!name.empty() && name.back() == ']')
        if (auto open = name.rfind('['); open != std::string_view::npos)
            return name.substr(0, open);
    return name;
}

} // namespace


namespace detail {

/// Indexes shared by all schematics of one result.
struct FactoryIndex {
    [[nodiscard]] const SourceNode* findNode(const CdcResult& result, std::string_view name) const {
        // Many drawings already carry every source location they need.
        std::call_once(nodeNamesReady_, [&] { indexLocationNodes(result); });
        if (const auto found = locationNodes_.find(name); found != locationNodes_.end())
            return found->second;
        if (allNamesIndexed_)
            return nullptr;
        // Keep lookups exact if another kind of drawing node supplies a name.
        const auto found = std::ranges::find(result.nodes, name, &SourceNode::name);
        return found == result.nodes.end() ? nullptr : &*found;
    }

    std::map<std::pair<std::size_t, Pin>, std::vector<std::size_t>> byDestination; ///< (register, pin) -> paths

private:
    void indexLocationNodes(const CdcResult& result) const {
        // A path can refer to several node names. For dense results, a
        // single pass over the nodes avoids preparing and matching a list.
        constexpr std::size_t nodesPerPath = 4;
        allNamesIndexed_ = result.paths.size() > result.nodes.size() / nodesPerPath;
        if (allNamesIndexed_) {
            locationNodes_.reserve(result.nodes.size());
            for (const auto& node : result.nodes)
                locationNodes_.try_emplace(node.name, &node);
            return;
        }

        const auto want = [&](std::string_view name) { locationNodes_.try_emplace(withoutBit(name), nullptr); };
        for (const auto& path : result.paths) {
            if (path.srcLoc.file.empty())
                want(path.srcName);
            if (path.dstLoc.file.empty())
                want(path.dstName);
            for (const auto& step : path.steps)
                if (step.loc.file.empty() && step.kind.starts_with("logic:"))
                    want(step.name);
            for (const auto& stage : path.syncRegisters) {
                want(stage); // Qualifiers are named directly.
                want(withoutBit(stage)); // Chain nodes first remove their bit select.
            }
            for (const auto& meeting : path.reconvergences)
                if (meeting.loc.file.empty())
                    want(meeting.at);
        }
        auto remaining = locationNodes_.size();
        for (const auto& node : result.nodes) {
            if (remaining == 0)
                break;
            if (const auto found = locationNodes_.find(node.name); found != locationNodes_.end() && !found->second) {
                found->second = &node;
                --remaining;
            }
        }
    }

    mutable std::once_flag nodeNamesReady_;
    mutable bool allNamesIndexed_ = false;
    mutable std::unordered_map<std::string_view, const SourceNode*> locationNodes_;
};

} // namespace detail

const Node* Schematic::find(std::string_view name) const {
    for (const auto& n : nodes)
        if (n.name == name)
            return &n;
    return nullptr;
}

namespace {

/// Last component of a hierarchical name ("top.u_rx.meta" -> "meta").
std::string shortName(std::string_view full) {
    // Escaped identifiers and bit selects may contain dots inside brackets.
    int depth = 0;
    std::size_t cut = 0;
    for (std::size_t i = 0; i < full.size(); ++i) {
        const char c = full[i];
        if (c == '[')
            ++depth;
        else if (c == ']')
            --depth;
        else if (c == '.' && depth == 0)
            cut = i + 1;
    }
    return std::string(full.substr(cut));
}

std::string_view pinLabel(Pin pin) {
    switch (pin) {
        case Pin::Data: return "";
        case Pin::Enable: return "EN";
        case Pin::SyncReset: return "SRST";
        case Pin::AsyncReset: return "ARST";
    }
    return "";
}

bool isChainType(SyncType t) {
    return t == SyncType::TwoFlop || t == SyncType::ThreeFlop || t == SyncType::MultiFlop || t == SyncType::Toggle ||
           t == SyncType::Gray || t == SyncType::ResetSync;
}

class Builder {
public:
    Builder(const CdcResult& r, const detail::FactoryIndex& index) : r_(r), ix_(index) {}

    Schematic build(std::size_t pathId, const BuildOptions& opt) {
        const CdcPath& focus = r_.paths.at(pathId);
        s_.focusPath = pathId;

        selectPaths(focus, pathId, opt.maxPaths);
        for (const auto id : s_.paths)
            addPath(r_.paths[id]);
        for (const auto id : s_.paths)
            addReconvergence(r_.paths[id]);

        if (!s_.paths.empty())
            if (const auto* output = r_.observedOutputFor(focus))
                addObservedOutput(focus, *output);

        if (!s_.paths.empty())
            if (const auto* readers = r_.internalReadersFor(focus))
                addInternalReaders(focus, *readers);

        s_.title = "Path #" + std::to_string(pathId) + ": " + shortName(focus.srcName) + " (" + focus.srcClockName +
                   ") -> " + shortName(focus.dstName) + " (" + focus.dstClockName + ")";
        if (focus.structure < r_.structures.size()) {
            const auto& st = r_.structures[focus.structure];
            if (st.paths.size() > 1)
                s_.title += "  [" + std::string(toString(st.type)) + " structure S" + std::to_string(st.id) + "]";
        }
        if (s_.qualifierTraceIncomplete)
            s_.title += " / control trace incomplete";
        return std::move(s_);
    }

private:
    void selectPaths(const CdcPath& focus, std::size_t pathId, std::size_t limit) {
        const auto include = [&](std::size_t id) {
            if (std::ranges::find(s_.paths, id) != s_.paths.end())
                return true;
            if (s_.paths.size() == limit) {
                s_.truncated = true;
                return false;
            }
            s_.paths.push_back(id);
            return true;
        };

        // Keep the focus and structure order before adding paths into the
        // same destination pins. Stop at the first omitted distinct path.
        if (!include(pathId))
            return;
        if (focus.structure < r_.structures.size())
            for (const auto id : r_.structures[focus.structure].paths)
                if (!include(id))
                    return;

        std::set<std::pair<std::size_t, Pin>> pins;
        for (const auto id : s_.paths)
            pins.emplace(r_.paths[id].dstRegister, r_.paths[id].pin);
        for (const auto& key : pins)
            if (const auto it = ix_.byDestination.find(key); it != ix_.byDestination.end())
                for (const auto id : it->second)
                    if (!include(id))
                        return;
    }

    SourceLocation locOf(std::string_view name) const {
        const auto* node = ix_.findNode(r_, withoutBit(name));
        return node ? node->loc : SourceLocation{};
    }

    std::size_t node(const std::string& name, NodeKind kind, const std::string& clock, std::size_t path,
                     SourceLocation loc = {}) {
        auto it = index_.find(name);
        if (it == index_.end()) {
            Node n;
            n.id = s_.nodes.size();
            n.kind = kind;
            n.name = name;
            n.label = shortName(name);
            n.clock = clock;
            n.loc = loc.file.empty() ? locOf(name) : loc;
            s_.nodes.push_back(std::move(n));
            it = index_.emplace(name, s_.nodes.size() - 1).first;
        }
        Node& n = s_.nodes[it->second];
        if (n.clock.empty())
            n.clock = clock;
        if (std::ranges::find(n.paths, path) == n.paths.end())
            n.paths.push_back(path);
        return it->second;
    }

    Edge* edge(std::size_t from, std::size_t to, EdgeKind kind, const std::string& label, std::size_t path) {
        if (from == to)
            return nullptr;
        for (auto& e : s_.edges)
            if (e.from == from && e.to == to && e.kind == kind && ((kind != EdgeKind::Reader && kind != EdgeKind::Qualifier) || e.label == label)) {
                if (std::ranges::find(e.paths, path) == e.paths.end())
                    e.paths.push_back(path);
                return &e;
            }
        Edge e;
        e.from = from;
        e.to = to;
        e.kind = kind;
        e.label = label;
        e.paths.push_back(path);
        const auto& a = s_.nodes[from].clock;
        const auto& b = s_.nodes[to].clock;
        e.crossesClocks = !a.empty() && !b.empty() && a != b;
        s_.edges.push_back(std::move(e));
        return &s_.edges.back();
    }

    static NodeKind kindOfSource(const CdcResult& r, const CdcPath& p) {
        const auto& n = r.nodes.at(p.srcNode);
        if (n.elemWidth > 0)
            return NodeKind::Memory;
        switch (n.kind) {
            case SourceKind::Register: return NodeKind::Register;
            case SourceKind::Latch: return NodeKind::Latch;
            case SourceKind::PrimaryInput: return NodeKind::Input;
            case SourceKind::BlackBox: return NodeKind::BlackBox;
        }
        return NodeKind::Register;
    }

    void addPath(const CdcPath& p) {
        // Source -> logic -> destination, following the reconstructed steps.
        // Nets and ports become edge labels.
        const std::string srcClock = p.srcUnclocked ? std::string() : p.srcClockName;
        std::size_t prev = node(p.srcName, kindOfSource(r_, p), srcClock, p.id, p.srcLoc);
        s_.nodes[prev].roles |= kSource;
        std::string net;
        for (std::size_t i = 1; i < p.steps.size(); ++i) {
            const auto& st = p.steps[i];
            if (st.kind == "net" || st.kind == "port") {
                net = shortName(st.name);
                continue;
            }
            const bool last = i + 1 == p.steps.size();
            if (last)
                break;
            if (st.kind.starts_with("logic:")) {
                const std::size_t n = node(st.name, NodeKind::Logic, "", p.id, st.loc);
                s_.nodes[n].label = st.kind.substr(6);
                edge(prev, n, EdgeKind::Path, net, p.id);
                prev = n;
                net.clear();
            }
        }
        const std::size_t dst = node(p.dstName, NodeKind::Register, p.dstClockName, p.id, p.dstLoc);
        Node& d = s_.nodes[dst];
        d.roles |= kDestination;
        d.status = std::max(d.status, p.reviewStatus());
        std::string label(pinLabel(p.pin));
        if (label.empty())
            label = net;
        edge(prev, dst, EdgeKind::Path, label, p.id);

        // Synchronizer stages after the first one.
        if (isChainType(p.syncType) && p.syncRegisters.size() > 1) {
            std::size_t stage = dst;
            for (std::size_t k = 1; k < p.syncRegisters.size(); ++k) {
                const auto name = withoutBit(p.syncRegisters[k]);
                if (name == p.dstName && withoutBit(p.syncRegisters[k - 1]) == p.dstName)
                    continue; // vector shift register: stages inside the destination register
                const std::size_t n = node(std::string(name), NodeKind::Register, p.dstClockName, p.id);
                s_.nodes[n].roles |= kSyncStage;
                edge(stage, n, EdgeKind::Chain, "", p.id);
                stage = n;
            }
            lastStage_[p.id] = stage;
        }
        else {
            lastStage_[p.id] = dst;
        }

        // Synchronized qualifier of captured data.
        const bool qualified = p.syncType == SyncType::QualifiedData || p.syncType == SyncType::Handshake ||
                               p.syncType == SyncType::AsyncFifo;
        if (qualified && r_.qualifierControlFor(p)) {
            addQualifierControl(p, *r_.qualifierControlFor(p));
        }
        else if (qualified && !p.syncRegisters.empty()) {
            const std::size_t q = node(p.syncRegisters.front(), NodeKind::Register, p.dstClockName, p.id);
            s_.nodes[q].roles |= kQualifier;
            edge(q, dst, EdgeKind::Qualifier, "EN/SEL", p.id);
        }
    }

    void addQualifierControl(const CdcPath& path, const QualifierControl& control) {
        const auto addRegister = [&](const QualifierRegister& reg) {
            const bool capture = reg.node == path.dstRegister;
            const bool root = (reg.node == control.root.node && reg.bit == control.root.bit) ||
                std::ranges::any_of(control.roots, [&](const auto& tap) {
                    return tap.node == reg.node && tap.bit == reg.bit;
                });
            const auto base = withoutBit(reg.name);
            // Independent lanes of a vector synchronizer share one register
            // block. Bits that are successive samples in a packed shift chain
            // must remain separate, as must retimed control states.
            bool packedStages = false;
            if (root && control.synchronizerPath < r_.paths.size())
                packedStages = std::ranges::count_if(r_.paths[control.synchronizerPath].syncRegisters,
                    [&](const auto& stage) {return withoutBit(stage) == base;}) > 1;
            const auto name = capture ? path.dstName : root && !packedStages ? std::string(base) : reg.name;
            const auto loc = reg.node < r_.nodes.size() ? r_.nodes[reg.node].loc : SourceLocation{};
            const auto id = node(name, NodeKind::Register, reg.clock, path.id, loc);
            auto& n = s_.nodes[id];
            if (!capture) {
                n.roles |= root ? kQualifier : kQualifierState;
                const auto description = reg.name + "\nsampling edge: " + reg.samplingEdge +
                                         "\ncontrol dependency; protocol timing is not verified";
                if (n.detail.find(reg.name + "\nsampling edge:") == std::string::npos) {
                    if (!n.detail.empty())
                        n.detail += "\n";
                    n.detail += description;
                }
            }
            return id;
        };
        addRegister(control.root);
        for (const auto& dependency : control.dependencies) {
            const auto source = addRegister(dependency.source);
            const auto target = addRegister(dependency.target);
            auto label = dependency.pin == Pin::Data ? std::string("D") : std::string(pinLabel(dependency.pin));
            label += dependency.direct ? (dependency.inverted ? " inverted" : "") : " via logic";
            if (auto* e = edge(source, target, EdgeKind::Qualifier, label, path.id)) {
                const auto description = dependency.source.name + " -> " + dependency.target.name + "." +
                            std::string(toString(dependency.pin)) +
                            (dependency.direct ? (dependency.inverted ? " (inverted wire)" : " (wire)")
                                               : " (through combinational logic; other inputs omitted)") +
                            "; dependency evidence only, protocol timing not verified";
                if (!e->detail.empty())
                    e->detail += "\n";
                e->detail += description;
            }
        }
        if (!control.complete) {
            s_.qualifierTraceIncomplete = true;
            s_.nodes[addRegister(control.root)].detail += "\ncontrol trace incomplete: bounded dependency examples only";
        }
    }

    void addObservedOutput(const CdcPath& path, const ObservedOutput& output) {
        std::optional<std::size_t> previous;
        for (std::size_t i = 0; i < output.stages.size(); ++i) {
            const auto& stage = output.stages[i];
            auto name = std::string(withoutBit(stage.name));
            if (name == withoutBit(path.dstName))
                name = path.dstName;
            const auto loc = stage.node < r_.nodes.size() ? r_.nodes[stage.node].loc : SourceLocation{};
            const auto current = node(name, NodeKind::Register, path.dstClockName, path.id, loc);
            s_.nodes[current].roles |= i == 0 ? kDestination : kSyncStage;
            if (previous)
                edge(*previous, current, EdgeKind::Chain, "", path.id);
            else if (name != path.dstName && path.pin == Pin::AsyncReset) {
                const auto source = node(path.srcName, kindOfSource(r_, path), path.srcUnclocked ? "" : path.srcClockName,
                                         path.id, path.srcLoc);
                edge(source, current, EdgeKind::Path, "ARST group", path.id);
            }
            previous = current;
        }
        if (!previous)
            return;
        const auto addPort = [&](const std::string& name, const SourceLocation& loc, OutputConnection connection) {
            const auto out = node("output:" + name, NodeKind::Output, "", path.id, loc);
            auto& n = s_.nodes[out];
            n.label = shortName(name);
            n.observedStages = static_cast<std::uint32_t>(output.stages.size());
            n.outputConnection = connection;
            n.status = path.reviewStatus();
            n.detail = name + "\nearliest observed output\n" + std::string(outputConnectionLabel(connection)) +
                       " " + outputStageLabel(output.stages.size()) +
                       " from " + output.stages.back().name;
            // Each port already shows its depth. Repeated labels overlap on a fanout.
            const auto label = output.otherOutputs.empty() ? "stage " + std::to_string(output.stages.size()) : "";
            edge(*previous, out, EdgeKind::Output, label, path.id);
        };
        addPort(output.name, output.loc, output.connection);
        for (const auto& port : output.otherOutputs)
            addPort(port.name, port.loc, port.connection);
    }

    void addInternalReaders(const CdcPath& path, const InternalResetReaders& readers) {
        for (std::size_t index = 0; index < readers.examples.size(); ++index) {
            const auto& reader = readers.examples[index];
            if (reader.node >= r_.nodes.size())
                continue;
            const auto& target = r_.nodes[reader.node];
            auto sourceName = std::string(withoutBit(reader.stageName));
            if (sourceName == withoutBit(path.dstName))
                sourceName = path.dstName;
            const auto source = node(sourceName, NodeKind::Register, path.dstClockName, path.id);
            const auto stage = index_.find(target.name);
            if (reader.equivalentDataSample && stage != index_.end() && stage->second != source &&
                (s_.nodes[stage->second].roles & kSyncStage)) {
                auto& n = s_.nodes[stage->second];
                n.roles |= kEquivalentControl;
                n.status = std::max(n.status, path.reviewStatus());
                if (auto* dependency = edge(source, stage->second, EdgeKind::Reader, "SRST = D", path.id)) {
                    dependency->equivalentDataSample = true;
                    dependency->detail = target.name + " synchronous control depends on " + reader.stageName +
                        (reader.direct ? (reader.inverted ? " through an inverter" : " directly") : " through combinational logic") +
                        "; equivalent to normal data sampling; no additional register or sampling stage";
                }
                continue;
            }
            const auto to = node("reader:" + std::to_string(path.id) + ":" + std::to_string(index),
                                 NodeKind::Reader, reader.clock, path.id, target.loc);
            auto& targetNode = s_.nodes[to];
            auto inputLabel = std::string(pinLabel(reader.pin));
            if (inputLabel.empty())
                inputLabel = "D";
            inputLabel += reader.direct ? (reader.inverted ? " inverted" : "") : " via logic";
            targetNode.label = shortName(target.name) + " (" + inputLabel + ") ← " + shortName(reader.stageName);
            targetNode.qualifiedLabel = target.name + " (" + inputLabel + ") ← " + reader.stageName;
            targetNode.status = path.reviewStatus();
            if (reader.equivalentDataSample)
                targetNode.roles |= kEquivalentControl;
            targetNode.detail = target.name + "\ninternal reader example\n" + std::string(toString(reader.pin)) +
                ": " + outputStageLabel(reader.samples) + " from " + reader.stageName +
                (reader.direct ? (reader.inverted ? "\nthrough an inverter" : "\ndirect dependency") : "\nthrough combinational logic") +
                (reader.clock.empty() ? "\ntarget clock unresolved or multiple" : "");
            auto label = std::string(pinLabel(reader.pin));
            if (label.empty())
                label = "D";
            if (!reader.direct)
                label = "logic: " + label;
            else if (reader.inverted)
                label = "~" + label;
            label += " #" + std::to_string(reader.samples);
            edge(source, to, EdgeKind::Reader, label, path.id);
        }
    }

    void addReconvergence(const CdcPath& p) {
        for (const auto& rv : p.reconvergences) {
            const std::size_t at = node(rv.at, NodeKind::Register, p.dstClockName, p.id, rv.loc);
            s_.nodes[at].roles |= kReconvergence;
            s_.nodes[at].status = std::max(s_.nodes[at].status, AnalysisStatus::PotentialRisk);
            const std::string label = rv.depth == 0 ? std::string() : "+" + std::to_string(rv.depth) + " reg";
            edge(lastStage_.at(p.id), at, EdgeKind::Reconvergence, label, p.id);
        }
    }

    const CdcResult& r_;
    Schematic s_;
    std::unordered_map<std::string, std::size_t> index_;
    const detail::FactoryIndex& ix_;
    std::unordered_map<std::size_t, std::size_t> lastStage_; ///< path -> its last synchronizer stage node
};

void describe(Schematic& s, const CdcResult& r) {
    for (auto& n : s.nodes) {
        std::string d = n.detail.empty() ? n.name : n.detail;
        switch (n.kind) {
            case NodeKind::Logic: d = "logic " + n.label + "\n" + n.name; break;
            case NodeKind::Memory: d += "\nmemory"; break;
            case NodeKind::Input: d += "\ninput port"; break;
            case NodeKind::Output: d += "\noutput port"; break;
            case NodeKind::Reader: d += "\nregister input dependency"; break;
            case NodeKind::BlackBox: d += "\nblack-box output"; break;
            case NodeKind::Latch: d += "\nlatch"; break;
            default: break;
        }
        if (!n.clock.empty())
            d += "\nclock: " + n.clock;
        std::vector<std::string> roles;
        if (n.roles & kSource)
            roles.emplace_back("crossing source");
        if (n.roles & kDestination)
            roles.emplace_back("first synchronizer stage / destination");
        if (n.roles & kSyncStage)
            roles.emplace_back("synchronizer stage");
        if (n.roles & kQualifier)
            roles.emplace_back("synchronized qualifier");
        if (n.roles & kQualifierState)
            roles.emplace_back("control register; not an additional synchronizer stage");
        if (n.roles & kReconvergence)
            roles.emplace_back("reconvergence point");
        if (n.roles & kEquivalentControl)
            roles.emplace_back("synchronous control equals normal data; no additional register or sampling stage");
        for (const auto& role : roles)
            d += "\n" + role;
        if (n.roles & kDestination)
            d += "\nstatus: " + std::string(toString(n.status));
        std::string ids;
        for (const auto id : n.paths)
            ids += (ids.empty() ? "" : " #") + std::to_string(id);
        d += "\npaths: #" + ids;
        if (!n.loc.file.empty())
            d += "\n" + toString(n.loc);
        (void)r;
        n.detail = std::move(d);
    }
}

/// Component boundaries ('.' outside brackets) of a hierarchical name.
std::vector<std::size_t> dots(std::string_view name) {
    std::vector<std::size_t> out;
    int depth = 0;
    for (std::size_t i = 0; i < name.size(); ++i) {
        if (name[i] == '[')
            ++depth;
        else if (name[i] == ']')
            --depth;
        else if (name[i] == '.' && depth == 0)
            out.push_back(i);
    }
    return out;
}

/// Registers with equal short names (u_w2r.s1 and u_r2w.s1) get as many
/// enclosing instance names as needed to tell them apart.
void disambiguate(Schematic& s) {
    for (int round = 0; round < 8; ++round) {
        std::unordered_map<std::string, std::vector<std::size_t>> byLabel;
        for (const auto& n : s.nodes)
            if (n.kind != NodeKind::Logic)
                byLabel[n.label].push_back(n.id);
        bool changed = false;
        for (const auto& [label, ids] : byLabel) {
            if (ids.size() < 2)
                continue;
            for (const auto id : ids) {
                Node& n = s.nodes[id];
                if (n.kind == NodeKind::Reader && !n.qualifiedLabel.empty()) {
                    if (n.label != n.qualifiedLabel) {
                        n.label = n.qualifiedLabel;
                        changed = true;
                    }
                    continue;
                }
                const auto d = dots(n.name);
                // The label covers the last k components; take k + 1.
                const std::size_t k = dots(n.label).size() + 1;
                const std::string longer = k >= d.size() + 1 ? n.name
                                           : k == d.size()   ? n.name
                                                             : n.name.substr(d[d.size() - k - 1] + 1);
                if (longer == n.label)
                    continue;
                n.label = longer;
                changed = true;
            }
        }
        if (!changed)
            break;
    }
}

} // namespace

SchematicFactory::SchematicFactory(const CdcResult& result)
    : result_(result), index_(std::make_unique<detail::FactoryIndex>()) {
    for (const auto& p : result.paths)
        index_->byDestination[{p.dstRegister, p.pin}].push_back(p.id);
}

SchematicFactory::~SchematicFactory() = default;

Schematic SchematicFactory::build(std::size_t pathId, const BuildOptions& options) const {
    Builder b(result_, *index_);
    Schematic s = b.build(pathId, options);
    disambiguate(s);
    describe(s, result_);
    return s;
}

Schematic buildForPath(const CdcResult& result, std::size_t pathId, const BuildOptions& options) {
    return SchematicFactory(result).build(pathId, options);
}

std::string observedOutputLabel(const cdc::ObservedOutput& output) {
    if (!output.otherOutputs.empty() && !output.stages.empty())
        return std::to_string(output.otherOutputs.size() + 1) + " output bits shown " +
               outputStageLabel(output.stages.size()) + " from " + shortName(output.stages.back().name) +
               (output.outputsOmitted ? " (more outputs omitted)" : "");
    return "Earliest output " + shortName(output.name) + ": " + outputStageLabel(output.stages.size()) +
           (output.stages.empty() ? "" : " from " + shortName(output.stages.back().name));
}

} // namespace opencdc::schematic
