#include "engine/ResultJson.h"

#include "engine/ClockPairs.h"

#include "core/PathUtil.h"
#include "core/Version.h"
#include "ir/Dump.h"
#include "rules/RuleEngine.h"
#include "rules/Waiver.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <ostream>
#include <span>
#include <sstream>
#include <string_view>
#include <vector>

namespace opencdc::engine {

namespace {

using nlohmann::json;

/// Streams JSON with the same layout as `json::dump(indent)`: members are
/// written by callbacks so that large arrays need not exist as one DOM.
class JsonWriter {
public:
    using Body = std::function<void(int level)>;
    using Emit = std::function<void(const json&)>;
    struct Member {
        std::string key;
        Body body;
    };

    JsonWriter(std::ostream& os, int indent) : os_(os), indent_(indent) {
        pending_.reserve(kChunkBytes);
    }

    void finish() {
        if (!pending_.empty()) {
            os_.write(pending_.data(), static_cast<std::streamsize>(pending_.size()));
            pending_.clear();
        }
    }

    void value(int level, const json& v) {
        // Invalid UTF-8 is replaced instead of throwing (source text may be Latin-1/GBK).
        const std::string text = v.dump(indent_, ' ', false, json::error_handler_t::replace);
        if (indent_ < 0 || level == 0) {
            append(text);
            return;
        }
        // Raw newlines only occur as layout (strings escape them).
        const std::string_view view(text);
        std::size_t from = 0;
        for (auto nl = text.find('\n'); nl != std::string::npos; nl = text.find('\n', from)) {
            append(view.substr(from, nl - from));
            newLine(level);
            from = nl + 1;
        }
        append(view.substr(from));
    }

    void object(int level, std::initializer_list<Member> members) {
        object(level, std::span(members.begin(), members.size()));
    }

    void object(int level, std::span<const Member> members) {
        if (members.empty()) {
            append("{}");
            return;
        }
        append("{");
        bool first = true;
        for (const auto& m : members) {
            open(level, first);
            append(json(m.key).dump());
            append(indent_ < 0 ? ":" : ": ");
            m.body(level + 1);
        }
        close(level, '}');
    }

    template <typename Produce>
    void arrayEntries(int level, const Produce& produce) {
        bool first = true;
        produce([&](const auto& entry) {
            if (first)
                append("["); // written lazily, so that an empty array stays "[]"
            open(level, first);
            entry(level + 1);
        });
        if (first)
            append("[]");
        else
            close(level, ']');
    }

    void array(int level, const std::function<void(const Emit&)>& produce) {
        arrayEntries(level, [&](const auto& emit) {
            produce([&](const json& v) { emit([&](int l) { value(l, v); }); });
        });
    }

private:
    static constexpr std::size_t kChunkBytes = 64 * 1024;

    void append(std::string_view bytes) {
        if (bytes.size() > kChunkBytes - pending_.size())
            finish();
        if (bytes.size() > kChunkBytes)
            os_.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        else
            pending_.append(bytes);
    }
    void newLine(int level) {
        append("\n");
        const auto spaces = static_cast<std::size_t>(indent_) * static_cast<std::size_t>(level);
        for (auto left = spaces; left > 0;) {
            if (pending_.size() == kChunkBytes)
                finish();
            const auto count = std::min(left, kChunkBytes - pending_.size());
            pending_.append(count, ' ');
            left -= count;
        }
    }
    void open(int level, bool& first) {
        if (!first)
            append(",");
        first = false;
        if (indent_ >= 0)
            newLine(level + 1);
    }
    void close(int level, char bracket) {
        if (indent_ >= 0)
            newLine(level);
        append(std::string_view(&bracket, 1));
    }

    std::ostream& os_;
    int indent_;
    std::string pending_;
};

json locationJson(const SourceLocation& loc) {
    if (loc.file.empty())
        return nullptr;
    return {{"file", loc.file}, {"line", loc.line}, {"column", loc.column}};
}

void writeInstances(JsonWriter& w, int level, const std::vector<frontend::InstanceInfo>& instances) {
    w.arrayEntries(level, [&](const auto& emit) {
        for (const auto& inst : instances) {
            emit([&](int l) {
                w.object(l, {
                    {"children", [&](int m) { writeInstances(w, m, inst.children); }},
                    {"definition", [&](int m) { w.value(m, inst.definition); }},
                    {"hierPath", [&](int m) { w.value(m, inst.hierPath); }},
                    {"location", [&](int m) { w.value(m, locationJson(inst.location)); }},
                    {"name", [&](int m) { w.value(m, inst.name); }},
                });
            });
        }
    });
}

void writeElaboration(JsonWriter& w, int level, const frontend::ElaborationSummary& e) {
    w.object(level, {
        {"definitions",
         [&](int l) {
             w.array(l, [&](const JsonWriter::Emit& emit) {
                 for (const auto& d : e.definitions)
                     emit(json{{"name", d.name}, {"kind", d.kind}, {"location", locationJson(d.location)}});
             });
         }},
        {"hierarchy", [&](int l) { writeInstances(w, l, e.topInstances); }},
        {"instanceCount", [&](int l) { w.value(l, e.instanceCount); }},
        {"parsedFiles",
         [&](int l) {
             w.array(l, [&](const JsonWriter::Emit& emit) {
                 for (const auto& f : e.parsedFiles)
                     emit(toUtf8(f));
             });
         }},
        {"searchedVerilogLibraryFiles",
         [&](int l) {
             w.array(l, [&](const JsonWriter::Emit& emit) {
                 for (const auto& f : e.searchedVerilogLibraryFiles)
                     emit(toUtf8(f));
             });
         }},
    });
}

json registerClockJson(const clock::ClockModel& clocks, const clock::RegisterClocking& capture) {
    auto edges = json::array();
    for (const auto& edge : capture.clocks)
        edges.push_back({{"clock", clocks.clock(edge.clock).name},
                         {"edge", edge.edge == ir::Edge::Pos ? "posedge" : "negedge"}});
    return {{"status", capture.status == clock::ClockStatus::Resolved   ? "resolved"
                        : capture.status == clock::ClockStatus::Constant ? "constant"
                                                                          : "unresolved"},
            {"clocks", std::move(edges)}, {"gated", capture.gated}, {"muxed", capture.muxed}, {"reason", capture.reason}};
}

json registerJson(const ir::Design& d, const ir::InstanceNode& inst, const ir::Register& r,
                  const clock::ClockModel* clocks) {
    const auto& b = d.body(inst.body);
    json resets = json::array();
    for (const auto& a : r.asyncResets)
        resets.push_back({{"signal", ir::formatSig(b, a.signal)},
                          {"activeHigh", a.activeHigh},
                          {"value", ir::formatSig(b, a.value)}});
    json reg = {{"instance", inst.hierPath},
                {"q", ir::formatSig(b, r.q)},
                {"width", r.q.width()},
                {"clock", ir::formatSig(b, r.clock.signal)},
                {"edge", r.clock.edge == ir::Edge::Pos ? "posedge" : "negedge"},
                {"asyncResets", std::move(resets)},
                {"location", locationJson(r.origin)}};
    reg["syncReset"] = r.syncReset ? json{{"signal", ir::formatSig(b, r.syncReset->signal)},
                                          {"activeHigh", r.syncReset->activeHigh},
                                          {"value", ir::formatSig(b, r.syncReset->value)}}
                                   : json(nullptr);
    reg["enable"] = r.enable ? json(ir::formatSig(b, *r.enable)) : json(nullptr);
    if (clocks) {
        const auto global =
            static_cast<std::size_t>(inst.registerBase) + static_cast<std::size_t>(&r - b.registers.data());
        reg["domain"] = registerClockJson(*clocks, clocks->registers.at(global));
    }
    return reg;
}

/// Flattened register list (one entry per register per instance) is capped.
constexpr std::size_t kMaxRegisters = 100000;

void writeRtl(JsonWriter& w, int level, const ir::Design& d, const clock::ClockModel* clocks) {
    const auto st = d.stats();
    bool truncated = false;
    w.object(level, {
        {"registers",
         [&](int l) {
             std::size_t n = 0;
             w.array(l, [&](const JsonWriter::Emit& emit) {
                 for (const auto& inst : d.instances)
                     for (const auto& r : d.body(inst.body).registers) {
                         if (n >= kMaxRegisters) {
                             truncated = true;
                             return;
                         }
                         ++n;
                         emit(registerJson(d, inst, r, clocks));
                     }
             });
         }},
        {"registersTruncated", [&](int l) { w.value(l, truncated); }},
        {"stats",
         [&](int l) {
             w.value(l, json{{"uniqueBodies", st.uniqueBodies}, {"instances", st.instances},
                             {"nets", st.nets},                 {"cells", st.cells},
                             {"registers", st.registers},       {"registerBits", st.registerBits},
                             {"latches", st.latches},           {"unsupported", st.unsupported}});
         }},
        {"unsupported",
         [&](int l) {
             json unsupported = json::array();
             for (const auto& u : d.unsupported)
                 unsupported.push_back(
                     {{"code", u.code}, {"module", u.module}, {"what", u.what}, {"location", locationJson(u.loc)}});
             w.value(l, unsupported);
         }},
    });
}

json clockConstraintsJson(const clock::ClockModel& m, const constraints::ConstraintSet& cons) {
    json files = json::array();
    for (const auto& f : cons.files)
        files.push_back(toUtf8(f));
    json j = {{"files", std::move(files)},
              {"clockDefinitions", cons.clocks.size()},
              {"clockGroups", cons.groups.size()},
              {"inputDelays", cons.inputDelays.size()},
              {"outputDelays", cons.outputDelays.size()},
              {"clockExceptions", cons.clockExceptions.size()},
              {"pathExceptions", cons.pathExceptions.size()},
              {"ignoredCommands", cons.ignoredCommands}};
    const auto appendLimits = [&](const char* key, const auto& entries) {
        if (entries.empty())
            return;
        auto limits = json::array();
        for (const auto& limit : entries) {
            limits.push_back({{"scope", limit.clockScope ? "clock" : "path"},
                              {"from", limit.from},
                              {"to", limit.to},
                              {"value", limit.value ? json(*limit.value) : json(nullptr)},
                              {"unit", limit.unit},
                              {"origin", limit.deferred ? "deferred" : "literal"},
                              {"status", limit.value ? "resolved" : "unresolved"},
                              {"location", locationJson(limit.location)}});
            if (limit.clockInclusive)
                limits.back()["mode"] = "clock-inclusive";
            if (limit.boundary == constraints::TimingBoundary::ConfigurationClock)
                limits.back()["endpointType"] = "configuration-clock";
            if (limit.boundary == constraints::TimingBoundary::PhyReset)
                limits.back()["endpointType"] = "phy-reset";
        }
        j[key] = std::move(limits);
    };
    appendLimits("maxDelayLimits", m.maxDelayLimits);
    appendLimits("minDelayLimits", m.minDelayLimits);
    if (!m.multicyclePaths.empty()) {
        auto multicycles = json::array();
        for (const auto& path : m.multicyclePaths) {
            auto selectors = json::array();
            for (const auto& selector : path.selectors)
                selectors.push_back({{"option", selector.option}, {"selection", selector.selection},
                                     {"clocks", selector.clocks}});
            multicycles.push_back({{"cycles", path.cycles}, {"check", path.hold ? "hold" : "setup"},
                                   {"reference", path.start ? "start" : "end"},
                                   {"transition", path.transition.empty() ? "both" : path.transition},
                                   {"selectorStatus", path.matched ? "matched" : "unresolved"},
                                   {"selectors", std::move(selectors)}, {"location", locationJson(path.location)}});
            if (!path.scope.empty())
                multicycles.back()["instanceScope"] = path.scope;
        }
        j["multicyclePaths"] = std::move(multicycles);
    }
    return j;
}

void writeClockAnalysis(JsonWriter& w, int level, const clock::ClockModel& m,
                        const constraints::ConstraintSet* cons, UnknownClockPolicy policy) {
    std::vector<JsonWriter::Member> members;
    members.push_back({"clocks", [&](int l) {
        w.array(l, [&](const JsonWriter::Emit& emit) {
            for (const auto& c : m.clocks) {
                json entry{{"name", c.name},
                          {"kind", clock::toString(c.kind)},
                          {"source", c.sourceName},
                          {"master", c.master.valid() ? json(m.clock(c.master).name) : json(nullptr)},
                          {"periodNs", c.periodNs ? json(*c.periodNs) : json(nullptr)},
                          {"frequencyMHz", c.periodNs && *c.periodNs > 0 ? json(1000.0 / *c.periodNs) : json(nullptr)},
                          {"periodRatio", c.periodRatio ? json(*c.periodRatio) : json(nullptr)},
                          {"periodBasis", c.periodBasis.empty() ? json(nullptr) : json(c.periodBasis)},
                          {"waveform", c.waveform},
                          {"definedAt", locationJson(c.definedAt)},
                          {"posedgeRegisters", c.posedgeRegisters},
                          {"negedgeRegisters", c.negedgeRegisters},
                          {"gatedRegisters", c.gatedRegisters},
                          {"aliases", c.aliases}};
                if (!c.blackBoxSources.empty()) {
                    auto sources = json::array();
                    for (const auto& source : c.blackBoxSources)
                        sources.push_back({{"signal", source.signalName}, {"instance", source.instance},
                                           {"module", source.module}, {"location", locationJson(source.location)}});
                    entry["blackBoxSources"] = std::move(sources);
                }
                if (!c.ambiguousBlackBoxSources.empty()) {
                    auto sources = json::array();
                    for (const auto& source : c.ambiguousBlackBoxSources)
                        sources.push_back({{"signal", source.signalName}, {"location", locationJson(source.location)}});
                    entry["ambiguousBlackBoxSources"] = std::move(sources);
                }
                emit(entry);
            }
        });
    }});
    if (cons)
        members.push_back({"constraints", [&](int l) { w.value(l, clockConstraintsJson(m, *cons)); }});
    members.insert(members.end(), {
        {"latches", [&](int l) { w.value(l, m.latchCount); }},
        {"registersResolved", [&](int l) { w.value(l, m.resolvedRegisters()); }},
        {"registersUnresolved", [&](int l) { w.value(l, m.unresolvedRegisters()); }},
        {"relations", [&](int l) {
            w.array(l, [&](const JsonWriter::Emit& emit) {
                json pair{{"a", ""}, {"b", ""}, {"relation", ""}, {"reason", ""}};
                auto& launchName = pair["a"].get_ref<std::string&>();
                auto& captureName = pair["b"].get_ref<std::string&>();
                auto& relationText = pair["relation"].get_ref<std::string&>();
                auto& reasonText = pair["reason"].get_ref<std::string&>();
                bool hasReverse = false;
                for (std::size_t i = 0; i < m.clocks.size(); ++i) {
                    const clock::ClockId a{static_cast<std::uint32_t>(i)};
                    launchName = m.clocks[i].name;
                    for (std::size_t k = i + 1; k < m.clocks.size(); ++k) {
                        const clock::ClockId b{static_cast<std::uint32_t>(k)};
                        const auto forward = m.relation(a, b);
                        const auto reverse = m.relation(b, a);
                        const auto& forwardReason = m.reason(a, b);
                        const auto& reverseReason = m.reason(b, a);
                        captureName = m.clocks[k].name;
                        relationText = clock::toString(forward);
                        reasonText = forwardReason;
                        const bool needsReverse = forward != reverse || forwardReason != reverseReason;
                        if (needsReverse) {
                            pair["reverseRelation"] = clock::toString(reverse);
                            pair["reverseReason"] = reverseReason;
                        }
                        else if (hasReverse) {
                            pair.erase("reverseRelation");
                            pair.erase("reverseReason");
                        }
                        hasReverse = needsReverse;
                        emit(pair);
                    }
                }
            });
        }},
        {"unknownRelationPolicy", [&](int l) { w.value(l, toString(policy)); }},
    });
    w.object(level, members);
}

json pathJson(const cdc::CdcResult& c, const cdc::CdcPath& p) {
    json conds = json::array();
    for (const auto& cd : p.conditions)
        conds.push_back({{"text", cd.text}, {"satisfied", cd.satisfied}});
    json steps = json::array();
    for (const auto& s : p.steps)
        steps.push_back({{"name", s.name}, {"kind", s.kind}, {"location", locationJson(s.loc)}});
    json hits = json::array();
    for (const auto& h : p.hits)
        hits.push_back({{"rule", h.ruleId},
                        {"severity", toString(h.severity)},
                        {"status", cdc::toString(h.status)},
                        {"message", h.message},
                        {"waiver", h.waiver.empty() ? nlohmann::json(nullptr) : nlohmann::json(h.waiver)}});
    json pj = {{"id", p.id},
                     {"fingerprint", p.fingerprint},
                     {"sourceClock", p.srcClockName},
                     {"destinationClock", p.dstClockName},
                     {"clockRelation", clock::toString(p.relation)},
                     {"sourceRegister", p.srcName},
                     {"sourceKind", cdc::toString(c.nodes.at(p.srcNode).kind)},
                     {"destinationRegister", p.dstName},
                     {"crossingSignal", p.crossingSignal},
                     {"pin", cdc::toString(p.pin)},
                     {"width", p.width},
                     {"class", cdc::toString(p.cls)},
                     {"throughLogic", p.throughLogic},
                     {"synchronizerType", cdc::toString(p.syncType)},
                     {"synchronizerStages", p.syncStages},
                     {"synchronizerStatus", cdc::toString(p.syncStatus)},
                     {"synchronizerRegisters", p.syncRegisters},
                     {"conditions", std::move(conds)},
                     {"unverifiedConditions", p.unverified},
                     {"notes", p.notes},
                     {"timingException", p.timingException},
                     {"hierarchicalPath", std::move(steps)},
                     {"sourceLocation", locationJson(p.srcLoc)},
                     {"destinationLocation", locationJson(p.dstLoc)},
                     {"ruleHits", std::move(hits)},
                     {"status", cdc::toString(p.status)}};
    if (const auto* control = c.qualifierControlFor(p)) {
        const auto reg = [&](const cdc::QualifierRegister& stage) {
            return json{{"register", stage.name}, {"bit", stage.bit}, {"clock", stage.clock},
                        {"edge", stage.samplingEdge},
                        {"location", stage.node < c.nodes.size() ? locationJson(c.nodes[stage.node].loc) : json(nullptr)}};
        };
        json dependencies = json::array();
        for (const auto& link : control->dependencies)
            dependencies.push_back({{"source", reg(link.source)}, {"target", reg(link.target)},
                                    {"pin", cdc::toString(link.pin)}, {"direct", link.direct}, {"inverted", link.inverted}});
        json roots = json::array();
        for (const auto& tap : control->roots)
            roots.push_back(reg(tap));
        pj["qualifierControl"] = {{"root", reg(control->root)}, {"roots", std::move(roots)}, {"synchronizerPath", control->synchronizerPath},
                                 {"complete", control->complete}, {"dependencies", std::move(dependencies)},
                                 {"scope", "register-input dependencies; protocol timing not verified"}};
    }
    pj["waived"] = p.waived;
    pj["sourceUnclocked"] = p.srcUnclocked;
    pj["groupSize"] = p.groupSize;
    pj["groupMembers"] = p.groupMembers;
    pj["sourceMayPulse"] = p.sourceMayPulse;
    pj["bitsReadTogether"] = p.bitsCombined;
    pj["splitWith"] = p.splitWith;
    pj["splitBits"] = p.splitBits;
    pj["mixedClocks"] = p.mixedClocks;
    json rv = json::array();
    for (const auto& r : p.reconvergences)
        rv.push_back({{"at", r.at},
                      {"location", locationJson(r.loc)},
                      {"depth", r.depth},
                      {"paths", r.paths},
                      {"partners", r.partners}});
    pj["reconvergences"] = std::move(rv);
    pj["structure"] = p.structure < c.structures.size() ? json(p.structure) : json(nullptr);
    return pj;
}

json cdcSmall(const cdc::CdcResult& c) {
    json j;
    const auto& st = c.stats;
    j["stats"] = {{"paths", st.paths},
                  {"synchronized", st.synchronized},
                  {"unsynchronized", st.unsynchronized},
                  {"synchronizers", st.synchronizers},
                  {"unknownRelation", st.unknownRelation},
                  {"excludedNoDomainSources", st.excludedNoDomainSources},
                  {"excludedUnclockedDestinations", st.excludedUnclockedDestinations},
                  {"asyncResetCrossings", st.asyncResetCrossings},
                  {"resetSynchronizers", st.resetSynchronizers},
                  {"reconvergencePoints", st.reconvergencePoints},
                  {"waivedHits", st.waivedHits},
                  {"combLoops", st.combLoops},
                  {"outputCrossings", st.outputCrossings}};
    json byRule = json::object();
    for (const auto& [id, n] : rules::countHits(c))
        byRule[id] = n;
    j["hitsByRule"] = std::move(byRule);
    json pairs = json::array();
    for (const auto& cp : summarizeClockPairs(c))
        pairs.push_back({{"sourceClock", cp.srcClock},
                         {"destinationClock", cp.dstClock},
                         {"relation", cp.relation},
                         {"paths", cp.paths},
                         {"synchronized", cp.synchronized},
                         {"violations", cp.violations},
                         {"potentialRisk", cp.potentialRisk},
                         {"needsReview", cp.needsReview}});
    j["clockPairs"] = std::move(pairs);

    json rulesMeta = json::array();
    const auto registry = rules::RuleRegistry::standard();
    for (const auto& r : registry.rules()) {
        const auto& m = r->meta();
        rulesMeta.push_back({{"id", m.id},
                             {"title", m.title},
                             {"defaultSeverity", toString(m.defaultSeverity)},
                             {"fixSuggestion", m.fixSuggestion}});
    }
    j["rules"] = std::move(rulesMeta);


    json waivers = json::array();
    for (const auto& w : c.waivers)
        waivers.push_back({{"id", w.id},
                           {"rule", w.rule},
                           {"fingerprint", w.fingerprint},
                           {"source", w.source},
                           {"destination", w.destination},
                           {"timingException", w.timingException},
                           {"reason", w.reason},
                           {"author", w.author},
                           {"expires", w.expires},
                           {"location", locationJson(w.loc)},
                           {"expired", w.expired},
                           {"expiresInDays", w.expiresInDays >= 0 ? json(w.expiresInDays) : json(nullptr)},
                           {"state", std::string(rules::waiverState(w))},
                           {"uses", w.uses}});
    j["waivers"] = std::move(waivers);

    json outputs = json::array();
    for (const auto& o : c.outputs)
        outputs.push_back({{"ports", o.ports},
                           {"sources", o.sources},
                           {"outputClock", o.outClock},
                           {"sourceClock", o.srcClock},
                           {"relation", std::string(clock::toString(o.relation))},
                           {"location", locationJson(o.loc)},
                           {"fingerprint", o.fingerprint},
                           {"fingerprintVerified", o.fingerprintVerified},
                           {"waiver", o.waiver.empty() ? json(nullptr) : json(o.waiver)}});
    j["outputCrossings"] = std::move(outputs);
    return j;
}

void writeCdc(JsonWriter& w, int level, const cdc::CdcResult& c, const graph::DesignView* view,
              const clock::ClockModel* clocks) {
    const json small = cdcSmall(c);
    auto member = [&](const char* key) { return [&w, &small, key](int l) { w.value(l, small.at(key)); }; };
    const auto addBlackBoxDrivers = [view](json& connection, const std::optional<cdc::BlackBoxDriverEvidence>& evidence) {
        if (!view || !evidence)
            return;
        auto drivers = json::array();
        for (const auto& driver : evidence->drivers) {
            const auto info = cdc::blackBoxDriverInfo(*view, driver);
            drivers.push_back({{"instance", info.instance}, {"module", info.module},
                               {"location", locationJson(info.location)}});
        }
        connection["blackBoxDrivers"] = std::move(drivers);
        connection["blackBoxDriverEvidenceComplete"] = evidence->complete;
    };
    const auto connections = [&](const std::vector<cdc::SkippedConnection>& rows, int l) {
        w.array(l, [&](const JsonWriter::Emit& emit) {
            for (const auto& row : rows) {
                const auto& source = c.nodes.at(row.source);
                const auto& destination = c.nodes.at(row.destination);
                json connection{{"source", source.name},
                          {"sourceNode", row.source},
                          {"sourceKind", cdc::toString(source.kind)},
                          {"sourceLocation", locationJson(source.loc)},
                          {"destinationNode", row.destination},
                          {"destinationLocation", locationJson(destination.loc)},
                          {"destinationPin", row.pinName()},
                          {"missingClock", cdc::toString(row.missingClock)}};
                if (destination.kind == cdc::SourceKind::Latch) {
                    connection["destinationLatch"] = destination.name;
                    connection["destinationKind"] = cdc::toString(destination.kind);
                }
                else {
                    connection["destinationRegister"] = destination.name;
                }
                if (view && row.inputBits) {
                    auto ranges = json::array();
                    for (const auto& [first, last] : row.inputBits->ranges)
                        ranges.push_back(cdc::inputBitRangeName(*view, source, first, last));
                    connection["sourceBitRanges"] = std::move(ranges);
                    connection["sourceBitsComplete"] = row.inputBits->complete;
                }
                if (const auto* capture = cdc::skippedRegisterCapture(clocks, source.kind, destination, row))
                    connection["captureClocking"] = registerClockJson(*clocks, *capture);
                addBlackBoxDrivers(connection, row.blackBoxDrivers);
                emit(connection);
            }
        });
    };
    w.object(level, {
        {"clockPairs", member("clockPairs")},
        {"combinationalLoopCuts",
         [&](int l) {
             w.array(l, [&](const JsonWriter::Emit& emit) {
                 if (!view)
                     return;
                 const auto endpoint = [&](const cdc::LoopCutEndpoint& site) {
                     return json{{"signal", cdc::loopEndpointName(*view, site)},
                                 {"outputBit", site.outputBit ? json(*site.outputBit) : json(nullptr)},
                                 {"location", locationJson(cdc::loopEndpointLocation(*view, site))}};
                 };
                 for (const auto& cut : c.combinationalLoopCuts)
                     emit(json{{"dependency", endpoint(cut.dependency)}, {"dependent", endpoint(cut.dependent)}});
             });
         }},
        {"hitsByRule", member("hitsByRule")},
        {"outputCrossings", member("outputCrossings")},
        {"paths",
         [&](int l) {
             w.array(l, [&](const JsonWriter::Emit& emit) {
                 for (const auto& p : c.paths)
                     emit(pathJson(c, p));
             });
         }},
        {"rules", member("rules")},
        {"skippedConnections",
         [&](int l) {
             std::vector<JsonWriter::Member> members{
                 {"fromUnclockedSources", [&](int a) { connections(c.skippedFromUnclockedSources, a); }},
                 {"toUnclockedDestinations", [&](int a) { connections(c.skippedToUnclockedDestinations, a); }},
                 {"toTimedOutputs",
                  [&](int a) {
                      w.array(a, [&](const JsonWriter::Emit& emit) {
                          for (const auto& row : c.skippedToTimedOutputs) {
                              const auto& source = c.nodes.at(row.source);
                              json checks = json::array();
                              if (row.setup)
                                  checks.push_back("setup");
                              if (row.hold)
                                  checks.push_back("hold");
                              json output{{"source", source.name},
                                        {"sourceNode", row.source},
                                        {"sourceKind", cdc::toString(source.kind)},
                                        {"sourceLocation", locationJson(source.loc)},
                                        {"outputPort", row.port},
                                        {"outputLocation", locationJson(row.portLocation)},
                                        {"outputClock", row.clock},
                                        {"outputClockEdge", row.edgeName()},
                                        {"constraintLocation", locationJson(row.constraintLocation)},
                                        {"unverifiedChecks", std::move(checks)},
                                        {"missingClock", "source"}};
                              addBlackBoxDrivers(output, row.blackBoxDrivers);
                              emit(output);
                          }
                      });
                  }},
             };
             if (!c.uncheckedModuleConnections.empty()) {
                 members.push_back({"unknownModuleBoundaries", [&](int a) {
                     w.array(a, [&](const JsonWriter::Emit& emit) {
                         for (const auto& row : c.uncheckedModuleConnections)
                             emit(json{{"instance", row.instance}, {"module", row.module}, {"port", row.port},
                                       {"connectedSignal", row.signal}, {"location", locationJson(row.location)},
                                       {"reason", "unknown-module-internal-paths-and-port-timing-unavailable"}});
                     });
                 }});
             }
             w.object(l, members);
         }},
        {"stats", member("stats")},
        {"structures",
         [&](int l) {
             w.array(l, [&](const JsonWriter::Emit& emit) {
                 for (const auto& s : c.structures)
                     emit(json{{"id", s.id},
                               {"type", cdc::toString(s.type)},
                               {"name", s.name},
                               {"sourceClock", s.srcClock},
                               {"destinationClock", s.dstClock},
                               {"status", cdc::toString(s.status)},
                               {"paths", s.paths},
                               {"registers", s.registers},
                               {"notes", s.notes}});
             });
         }},
        {"waivers", member("waivers")},
    });
}

} // namespace

void writeJson(const AnalysisResult& r, std::ostream& os, int indent, const AcceptanceResult* acceptance) {
    // Large sections are streamed independently of the top-level metadata.
    // Keys are written in sorted order, as nlohmann::json would.
    json small;
    small["format"] = kResultFormatName;
    small["formatVersion"] = kResultFormatVersion;
    small["tool"] = {{"name", "OpenCDC Analyzer"}, {"version", kVersionString}};
    small["project"] = {{"name", r.project.name},
                        {"file", toUtf8(r.project.projectFile.empty() ? r.project.importedFrom
                                                                      : r.project.projectFile)},
                        {"top", r.project.top},
                        {"language", frontend::toString(r.project.effectiveLanguage())},
                        {"hdl", r.project.languageSummary()}};
    small["startedAtUtc"] = r.startedAtUtc;
    small["elapsedSeconds"] = r.elapsedSeconds;

    json stages = json::array();
    for (const auto& s : r.stages)
        stages.push_back(
            {{"name", s.name}, {"status", toString(s.status)}, {"detail", s.detail}, {"seconds", s.seconds}});
    small["stages"] = std::move(stages);

    small["summary"] = {{"errors", r.count(Severity::Error) + r.count(Severity::Fatal)},
                        {"warnings", r.count(Severity::Warning)},
                        {"infos", r.count(Severity::Info)}};
    // Explicit marker so that no consumer mistakes this for a CDC report.
    small["cdcAnalysisAvailable"] = r.cdc != nullptr;
    small["summary"]["violationsError"] = r.violations(Severity::Error);
    small["summary"]["violationsWarning"] = r.violations(Severity::Warning);
    small["summary"]["pathsPotentialRisk"] = r.pathsWithStatus(cdc::AnalysisStatus::PotentialRisk);
    small["summary"]["pathsNeedReview"] = r.pathsWithStatus(cdc::AnalysisStatus::NeedsReview);
    small["summary"]["waivedHits"] = r.waivedHits();

    if (acceptance) {
        json blockers = json::array();
        for (const auto& finding : acceptance->blockers)
            blockers.push_back({{"code", finding.code}, {"count", finding.count}, {"message", finding.message}});
        small["acceptance"] = {{"policyVersion", AcceptanceResult::policyVersion},
                               {"passed", acceptance->passed()},
                               {"blockers", std::move(blockers)}};
    }

    JsonWriter w(os, indent);
    auto member = [&](const char* key) { return [&w, &small, key](int l) { w.value(l, small.at(key)); }; };
    auto null = [&](int l) { w.value(l, json(nullptr)); };
    std::vector<JsonWriter::Member> members;
    for (auto it = small.begin(); it != small.end(); ++it)
        members.push_back({it.key(), member(it.key().c_str())});
    members.push_back({"cdc", r.cdc ? JsonWriter::Body([&](int l) {
        writeCdc(w, l, *r.cdc, r.view.get(), r.clocks.get());
    }) : null});
    members.push_back({"clockAnalysis", r.clocks ? JsonWriter::Body([&](int l) {
        writeClockAnalysis(w, l, *r.clocks, r.constraints.get(), r.project.options.unknownClockRelation);
    }) : null});
    members.push_back({"diagnostics", [&](int l) {
        w.array(l, [&](const JsonWriter::Emit& emit) {
            json entry{{"code", ""}, {"severity", ""}, {"message", ""}, {"location", nullptr}, {"notes", nullptr}};
            auto& code = entry["code"].get_ref<std::string&>();
            auto& severity = entry["severity"].get_ref<std::string&>();
            auto& message = entry["message"].get_ref<std::string&>();
            for (const auto& d : r.diagnostics) {
                code = d.code;
                severity = toString(d.severity);
                message = d.message;
                entry["location"] = locationJson(d.location);
                entry["notes"] = d.notes;
                emit(entry);
            }
        });
    }});
    members.push_back({"elaboration",
                       r.elaboration ? JsonWriter::Body([&](int l) { writeElaboration(w, l, *r.elaboration); }) : null});
    members.push_back({"rtl", r.design ? JsonWriter::Body([&](int l) { writeRtl(w, l, *r.design, r.clocks.get()); })
                                       : null});
    std::ranges::sort(members, {}, &JsonWriter::Member::key);
    w.object(0, members);
    w.finish();
}

std::string toJson(const AnalysisResult& r, int indent) {
    std::ostringstream os;
    writeJson(r, os, indent);
    return std::move(os).str();
}

} // namespace opencdc::engine
