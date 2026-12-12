#include "engine/Report.h"

#include "engine/Acceptance.h"
#include "engine/ClockPairs.h"
#include "engine/SdcSuggest.h"

#include "core/PathUtil.h"
#include "core/Version.h"
#include "ir/Dump.h"
#include "rules/RuleEngine.h"
#include "rules/Waiver.h"
#include "schematic/Schematic.h"

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <map>
#include <ranges>
#include <set>
#include <sstream>

#if defined(__APPLE__)
#    include "core/AtomicFile.h"
#endif

namespace opencdc::engine {

using namespace opencdc::cdc;

std::vector<std::string> pathReviewReasons(const cdc::CdcResult& result, const cdc::CdcPath& path) {
    std::vector<std::string> reasons;
    const auto* reset = result.resetRecognitionLimitFor(path);
    const auto* data = result.dataRecognitionLimitFor(path);
    const auto scope = [&](const cdc::ChainRecognitionLimit& limit, std::string_view kind) {
        reasons.push_back("Only the first " + std::to_string(limit.stages) + " " + std::string(kind) +
            " stages were checked. Last checked stage: '" + limit.lastStage + "'. First unchecked stage: '" +
            limit.nextStage + "'. The remaining chain is not verified by this path. Review all unverified conditions below.");
    };
    if (reset)
        scope(*reset, "reset");
    if (data)
        scope(*data, "data");
    if (path.singleStageReviewRequired)
        reasons.emplace_back(cdc::kSingleStageReviewReason);
    if (path.hasUnverifiedProtocol() && !reset && !data)
        reasons.emplace_back("Protocol conditions remain unverified. Review the conditions below.");
    return reasons;
}

std::string ruleCheckSummary(const cdc::CdcPath& path) {
    std::string summary;
    switch (path.status) {
        case cdc::AnalysisStatus::Safe:
            summary = "No unwaived rule violations. This does not verify the review conditions.";
            break;
        case cdc::AnalysisStatus::NeedsReview: summary = "Findings require review."; break;
        case cdc::AnalysisStatus::PotentialRisk: summary = "Findings include potential risk."; break;
        case cdc::AnalysisStatus::Violation: summary = "Findings include a violation."; break;
    }
    if (path.waived)
        summary += " Waived rule hits remain listed below.";
    return summary;
}

std::string outputSamplingSummary(const cdc::ObservedOutput& output, const cdc::CdcPath& path, std::uint32_t minimum) {
    const auto samples = output.stages.size();
    return std::to_string(samples) + (samples == 1 ? " sample" : " samples") +
           "; configured minimum " + std::to_string(minimum) + "; recognized chain " +
           std::to_string(path.syncStages) + (path.syncStages == 1 ? " stage" : " stages") +
           (samples < minimum ? "; below configured minimum" : "; configured minimum reached");
}

UnknownModuleCoverage summarizeUnknownModules(std::span<const cdc::UncheckedModuleConnection> rows) {
    UnknownModuleCoverage coverage;
    std::set<std::pair<ir::InstanceId, std::uint32_t>> drivers;
    for (const auto& row : rows) {
        if (drivers.emplace(row.driver.parent, row.driver.child).second)
            ++coverage.instancesByModule[row.module];
        if (!row.signal.empty())
            ++coverage.connectedPorts;
    }
    coverage.instances = drivers.size();
    return coverage;
}

namespace {

std::string esc(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (const char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c;
        }
    }
    return out;
}

std::string loc(const SourceLocation& l) {
    return l.file.empty() ? std::string() : toString(l);
}

void unresolvedClockDetails(std::ostream& out, const ir::Design& design, const clock::ClockModel& clocks) {
    const auto count = static_cast<std::size_t>(std::ranges::count(
        clocks.registers, clock::ClockStatus::Unresolved, &clock::RegisterClocking::status));
    if (count == 0)
        return;
    constexpr std::size_t limit = 500;
    out << "<h3 id=\"unresolved-registers\">Unresolved clock registers</h3>\n";
    if (count > limit)
        out << "<p>Showing " << limit << " of " << count << " unresolved registers. "
               "Load additional entries in the desktop Clock Domains view.</p>\n";
    out << "<table><tr><th>Register</th><th>Reason</th><th>Location</th></tr>\n";
    std::size_t shown = 0;
    for (const auto& node : design.instances) {
        const auto& body = design.body(node.body);
        for (std::size_t local = 0; local < body.registers.size() && shown < limit; ++local) {
            const auto& info = clocks.registers.at(static_cast<std::size_t>(node.registerBase) + local);
            if (info.status != clock::ClockStatus::Unresolved)
                continue;
            const auto& reg = body.registers[local];
            out << "<tr><td class=\"mono\">" << esc(node.hierPath + "." + ir::formatSig(body, reg.q)) << "</td><td>"
                << esc(info.reason);
            if (!info.clocks.empty()) {
                out << "<br>Known clock branches: ";
                bool first = true;
                for (const auto& branch : info.clocks) {
                    if (!first)
                        out << ", ";
                    first = false;
                    out << esc(clocks.clock(branch.clock).name) << (branch.edge == ir::Edge::Pos ? " (posedge)" : " (negedge)");
                }
            }
            out << "</td><td>" << esc(loc(reg.origin)) << "</td></tr>\n";
            ++shown;
        }
        if (shown == count || shown == limit)
            break;
    }
    out << "</table>\n";
}

constexpr std::size_t kSkippedDetailsLimit = 500;
constexpr std::string_view kBlackBoxStorageAnchor = "black-box-storage-";
constexpr std::string_view kBlackBoxOutputAnchor = "black-box-output-";

struct BlackBoxConnectionLink {
    std::string_view anchorPrefix;
    std::size_t row;
    std::string_view destination;
    std::string_view input;
};

struct BlackBoxConnections {
    std::size_t count = 0;
    std::vector<BlackBoxConnectionLink> links;
};

using BlackBoxConnectionIndex = std::map<std::pair<ir::InstanceId, std::uint32_t>, BlackBoxConnections>;
using BlackBoxClockIndex = std::map<clock::ClockId, BlackBoxConnections>;

struct BlackBoxConnectionReview {
    BlackBoxConnectionIndex byInstance;
    BlackBoxClockIndex byClock;
    std::vector<BlackBoxConnectionLink> incompleteLinks;
    std::size_t total = 0;
    std::size_t incomplete = 0;
};

std::string blackBoxInstanceAnchor(const BlackBoxDriver& driver) {
    return "black-box-instance-" + std::to_string(driver.parent.value) + "-" + std::to_string(driver.child);
}

void indexBlackBoxConnections(BlackBoxConnectionReview& review, auto&& rows, std::string_view anchorPrefix,
                              auto describe, auto visitClocks, bool indexInstances) {
    std::size_t rowNumber = 0;
    for (const auto& row : rows) {
        ++rowNumber;
        ++review.total;
        const bool shown = rowNumber <= kSkippedDetailsLimit;
        const auto [destination, input] = describe(row);
        const BlackBoxConnectionLink link{anchorPrefix, rowNumber, destination, input};
        const auto add = [&](BlackBoxConnections& connections) {
            ++connections.count;
            if (shown)
                connections.links.push_back(link);
        };
        visitClocks(row, [&](clock::ClockId id) { add(review.byClock[id]); });
        if (!cdc::hasCompleteBlackBoxDriverEvidence(row.blackBoxDrivers)) {
            ++review.incomplete;
            if (shown)
                review.incompleteLinks.push_back(link);
        }
        if (indexInstances && row.blackBoxDrivers) {
            for (const auto& driver : row.blackBoxDrivers->drivers)
                add(review.byInstance[{driver.parent, driver.child}]);
        }
    }
}

void blackBoxConnectionLinks(std::ostream& out, const std::vector<BlackBoxConnectionLink>& links) {
    out << "<ul>\n";
    for (const auto& link : links)
        out << "<li><a href=\"#" << link.anchorPrefix << link.row << "\">" << esc(link.destination) << "</a> ("
            << esc(link.input) << ")</li>\n";
    out << "</ul>\n";
}

void blackBoxReviewLink(std::ostream& out, const BlackBoxConnections& connections, std::string_view anchor) {
    if (connections.links.empty()) {
        out << connections.count << " outside the HTML preview";
        return;
    }
    out << "<a href=\"#" << anchor << "\">Review " << connections.links.size();
    if (connections.links.size() < connections.count)
        out << " of " << connections.count;
    out << "</a>";
}

void blackBoxIncompleteDetails(std::ostream& out, const BlackBoxConnectionReview& review) {
    if (!review.incomplete)
        return;
    out << "<h2 id=\"black-box-incomplete-evidence\">Incomplete black-box driver evidence</h2>\n"
           "<p>These skipped connections have partially attributed or unidentified drivers.</p>\n";
    if (review.incompleteLinks.size() < review.incomplete)
        out << "<p>Showing " << review.incompleteLinks.size() << " of " << review.incomplete
            << " connections with incomplete evidence in the HTML preview. "
               "JSON and the desktop view include the full list.</p>\n";
    if (review.incompleteLinks.empty())
        return;
    blackBoxConnectionLinks(out, review.incompleteLinks);
}

void blackBoxInstanceDetails(std::ostream& out, const graph::DesignView& view, const BlackBoxConnectionIndex& index) {
    if (std::ranges::none_of(index, [](const auto& entry) { return !entry.second.links.empty(); }))
        return;
    out << "<h2 id=\"black-box-connection-index\">Skipped connections by black-box instance</h2>\n"
           "<p>This index lists connections with confirmed driver evidence. "
           "Connections without a confirmed driver remain in the full black-box tables below.</p>\n";
    for (const auto& [key, instance] : index) {
        if (instance.links.empty())
            continue;
        const BlackBoxDriver driver{key.first, key.second};
        const auto info = blackBoxDriverInfo(view, driver);
        out << "<details open class=\"black-box-instance\" id=\"" << blackBoxInstanceAnchor(driver)
            << "\"><summary>" << esc(info.instance) << " (" << esc(info.module) << ") &middot; " << instance.links.size();
        if (instance.links.size() < instance.count)
            out << " of " << instance.count;
        out << " attributed connection(s)</summary>\n";
        blackBoxConnectionLinks(out, instance.links);
        out << "</details>\n";
    }
}

void blackBoxDriverDetails(std::ostream& out, const graph::DesignView* view,
                           const std::optional<cdc::BlackBoxDriverEvidence>& evidence) {
    if (!view || !evidence || evidence->drivers.empty()) {
        out << "Driver could not be determined";
        return;
    }
    bool first = true;
    for (const auto& driver : evidence->drivers) {
        if (!first)
            out << "<br>";
        first = false;
        const auto info = cdc::blackBoxDriverInfo(*view, driver);
        out << "<a href=\"#" << blackBoxInstanceAnchor(driver) << "\" title=\"" << esc(loc(info.location)) << "\">"
            << esc(info.instance) << " (" << esc(info.module) << ")</a>";
    }
    if (!evidence->complete)
        out << "<br>Driver evidence incomplete";
}

std::string clockDefinitionAnchor(clock::ClockId clock) {
    return "clock-definition-" + std::to_string(clock.index());
}

void clockDefinitionLink(std::ostream& out, const clock::ClockModel& clocks, clock::ClockId clock) {
    out << "<a href=\"#" << clockDefinitionAnchor(clock) << "\">" << esc(clocks.clock(clock).name) << "</a>";
}

std::string blackBoxClockAnchor(clock::ClockId clock) {
    return "black-box-clock-" + std::to_string(clock.index());
}

void blackBoxClockDetails(std::ostream& out, const clock::ClockModel& clocks, const BlackBoxClockIndex& index) {
    if (std::ranges::none_of(index, [](const auto& entry) { return !entry.second.links.empty(); }))
        return;
    out << "<h2>Skipped black-box connections by clock</h2>\n"
           "<p>Storage entries use known capture clocks. Timed output entries use a uniquely identified reference clock. "
           "A connection with several known capture clocks appears under each one.</p>\n";
    for (const auto& [id, connections] : index) {
        if (connections.links.empty())
            continue;
        out << "<div class=\"black-box-clock\" id=\"" << blackBoxClockAnchor(id) << "\"><h3>";
        clockDefinitionLink(out, clocks, id);
        out << " &middot; " << connections.count << " skipped connection(s)";
        if (connections.links.size() < connections.count)
            out << " &middot; " << connections.links.size() << " shown in the HTML preview";
        out << "</h3>\n";
        blackBoxConnectionLinks(out, connections.links);
        out << "</div>\n";
    }
}

void skippedCaptureLinks(std::ostream& out, const clock::ClockModel& clocks, const clock::RegisterClocking& capture) {
    bool linked = false;
    for (const auto& edge : capture.clocks) {
        if (linked)
            out << ", ";
        clockDefinitionLink(out, clocks, edge.clock);
        out << (edge.edge == ir::Edge::Pos ? " (rising)" : " (falling)");
        linked = true;
    }
    if (const auto qualifiers = skippedCaptureQualifiers(capture); !qualifiers.empty())
        out << (linked ? ", " : "") << esc(qualifiers);
}

void skippedClockDetails(std::ostream& out, const cdc::CdcResult& result,
                         auto&& rows, const graph::DesignView* view,
                         const clock::ClockModel* clocks, const char* anchor, const char* title,
                         std::string_view rowAnchorPrefix = {}) {
    const auto count = static_cast<std::size_t>(std::ranges::distance(rows));
    if (count == 0)
        return;
    constexpr auto limit = kSkippedDetailsLimit;
    const bool showDrivers = !rowAnchorPrefix.empty();
    out << "<h2 id=\"" << anchor << "\">" << title << "</h2>\n";
    if (count > limit)
        out << "<p>Showing " << limit << " of " << count
            << " skipped connections. JSON and the desktop view include the full list.</p>\n";
    const bool showCapture = clocks && std::ranges::any_of(rows, [&](const SkippedConnection& row) {
        return skippedRegisterCapture(clocks, result.nodes.at(row.source).kind, result.nodes.at(row.destination), row);
    });
    out << "<table><tr><th>Source</th><th>Source location</th><th>Destination</th>"
           "<th>Destination kind</th><th>Destination location</th><th>Input</th><th>Missing clock domain</th>";
    if (showCapture)
        out << "<th>Capture clock</th>";
    if (showDrivers)
        out << "<th>Driving black box</th>";
    out << "</tr>\n";
    std::size_t rowNumber = 0;
    for (const auto& row : rows | std::views::take(limit)) {
        const auto& src = result.nodes.at(row.source);
        const auto& dst = result.nodes.at(row.destination);
        out << "<tr";
        if (showDrivers)
            out << " class=\"black-box-connection\" id=\"" << rowAnchorPrefix << ++rowNumber << '"';
        out << "><td>" << esc(skippedSourceName(view, src, row)) << "</td><td>" << esc(loc(src.loc)) << "</td><td>"
            << esc(dst.name) << "</td><td>" << cdc::toString(dst.kind) << "</td><td>" << esc(loc(dst.loc))
            << "</td><td>" << row.pinName()
            << "</td><td>" << cdc::toString(row.missingClock) << "</td>";
        if (showCapture) {
            out << "<td>";
            if (const auto* capture = skippedRegisterCapture(clocks, src.kind, dst, row))
                skippedCaptureLinks(out, *clocks, *capture);
            out << "</td>";
        }
        if (showDrivers) {
            out << "<td>";
            blackBoxDriverDetails(out, view, row.blackBoxDrivers);
            out << "</td>";
        }
        out << "</tr>\n";
    }
    out << "</table>\n";
}

void skippedOutputDetails(std::ostream& out, const cdc::CdcResult& result, auto&& rows,
                          const char* anchor, const char* title, const clock::ClockModel* clocks,
                          const graph::DesignView* view = nullptr,
                          std::string_view rowAnchorPrefix = {}) {
    const auto count = static_cast<std::size_t>(std::ranges::distance(rows));
    if (count == 0)
        return;
    constexpr auto limit = kSkippedDetailsLimit;
    const bool showDrivers = !rowAnchorPrefix.empty();
    out << "<h2 id=\"" << anchor << "\">" << title << "</h2>\n";
    if (count > limit)
        out << "<p>Showing " << limit << " of " << count
            << " skipped connections. JSON and the desktop view include the full list.</p>\n";
    out << "<table><tr><th>Source</th><th>Source location</th><th>Output</th><th>Output location</th>"
           "<th>Reference clock</th><th>Unverified checks</th><th>Constraint location</th>";
    if (showDrivers)
        out << "<th>Driving black box</th>";
    out << "</tr>\n";
    std::size_t rowNumber = 0;
    for (const auto& row : rows | std::views::take(limit)) {
        const auto& source = result.nodes.at(row.source);
        out << "<tr";
        if (showDrivers)
            out << " class=\"black-box-connection\" id=\"" << rowAnchorPrefix << ++rowNumber << '"';
        out << "><td>" << esc(source.name) << "</td><td>" << esc(loc(source.loc)) << "</td><td>"
            << esc(row.port) << "</td><td>" << esc(loc(row.portLocation)) << "</td><td>";
        if (const auto clock = skippedOutputReferenceClock(clocks, row))
            clockDefinitionLink(out, *clocks, *clock);
        else
            out << esc(row.clock);
        out << " (" << row.edgeName() << ")</td><td>" << row.checksName() << "</td><td>"
            << esc(loc(row.constraintLocation)) << "</td>";
        if (showDrivers) {
            out << "<td>";
            blackBoxDriverDetails(out, view, row.blackBoxDrivers);
            out << "</td>";
        }
        out << "</tr>\n";
    }
    out << "</table>\n";
}

void uncheckedModuleDetails(std::ostream& out, const std::vector<cdc::UncheckedModuleConnection>& rows,
                            bool skippedStorage, bool skippedOutputs, const BlackBoxConnectionIndex& index) {
    if (rows.empty())
        return;
    constexpr std::size_t limit = 500;
    out << "<h2 id=\"unknown-module-boundaries\">Unknown module coverage</h2>\n"
           "<p>Internal paths and crossings through these black boxes were not checked. "
           "This table lists the visible boundary connections.</p>\n";
    const auto coverage = summarizeUnknownModules(rows);
    out << "<p>Unknown module types: " << coverage.instancesByModule.size()
        << " &middot; Instances: " << coverage.instances
        << " &middot; Ports connected to design signals: " << coverage.connectedPorts << "</p>\n";
    out << "<details><summary>Instances by module type</summary><ul>\n";
    for (const auto& [module, instances] : coverage.instancesByModule)
        out << "<li>" << esc(module) << " (" << instances << ")</li>\n";
    out << "</ul></details>\n";
    if (skippedStorage)
        out << "<p><a href=\"#skipped-black-box-sources\">Review skipped storage connections from black-box outputs</a></p>\n";
    if (skippedOutputs)
        out << "<p><a href=\"#skipped-black-box-timed-outputs\">Review skipped timed outputs driven by black boxes</a></p>\n";
    if (rows.size() > limit)
        out << "<p>Showing " << limit << " of " << rows.size()
            << " rows. JSON and the desktop view include the full list.</p>\n";
    out << "<table><tr><th>Instance</th><th>Module</th><th>Port</th><th>Connected signal</th><th>Location</th>"
           "<th>Attributed skipped connections</th></tr>\n";
    for (std::size_t i = 0; i < std::min(rows.size(), limit); ++i) {
        const auto& row = rows[i];
        out << "<tr><td>" << esc(row.instance) << "</td><td>" << esc(row.module) << "</td><td>" << esc(row.port)
            << "</td><td>" << (row.signal.empty() ? "No connected design signal" : esc(row.signal))
            << "</td><td>" << esc(loc(row.location)) << "</td><td>";
        const auto found = index.find({row.driver.parent, row.driver.child});
        if (found == index.end())
            out << "—";
        else
            blackBoxReviewLink(out, found->second, blackBoxInstanceAnchor(row.driver));
        out << "</td></tr>\n";
    }
    out << "</table>\n";
}

void loopCutDetails(std::ostream& out, const graph::DesignView& view,
                    const std::vector<cdc::CombinationalLoopCut>& cuts) {
    if (cuts.empty())
        return;
    constexpr std::size_t limit = 500;
    out << "<h2 id=\"loop-cuts\">Combinational loop cuts</h2>\n"
           "<p>One entry per cut made during traversal.</p>\n";
    if (cuts.size() > limit)
        out << "<p>Showing " << limit << " of " << cuts.size() << " cuts. JSON includes the full list.</p>\n";
    out << "<table><tr><th>Dependency</th><th>Source location</th><th>Dependent output</th>"
           "<th>Source location</th></tr>\n";
    for (std::size_t i = 0; i < std::min(cuts.size(), limit); ++i) {
        out << "<tr>";
        for (const auto* site : {&cuts[i].dependency, &cuts[i].dependent})
            out << "<td>" << esc(cdc::loopEndpointName(view, *site))
                << (site->outputBit ? "" : " (whole cell)") << "</td><td>"
                << esc(loc(cdc::loopEndpointLocation(view, *site))) << "</td>";
        out << "</tr>\n";
    }
    out << "</table>\n";
}

const char* statusClass(AnalysisStatus s) {
    switch (s) {
        case AnalysisStatus::Safe: return "safe";
        case AnalysisStatus::NeedsReview: return "review";
        case AnalysisStatus::PotentialRisk: return "risk";
        case AnalysisStatus::Violation: return "violation";
    }
    return "";
}

std::string badge(AnalysisStatus s, bool waived = false) {
    std::string text(toString(s));
    if (waived)
        text = "waived";
    return "<span class=\"badge " + std::string(waived ? "waived" : statusClass(s)) + "\">" + esc(text) + "</span>";
}

std::string fmt(double v, const char* f) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), f, v);
    return buf;
}

constexpr const char* kCss = R"(
body{font-family:-apple-system,"Segoe UI",Roboto,"Noto Sans",sans-serif;margin:24px;color:#222;background:#fff;font-size:14px}
h1{font-size:22px;margin:0 0 4px}h2{font-size:18px;margin:28px 0 8px;border-bottom:1px solid #ddd;padding-bottom:4px}
h3{font-size:15px;margin:18px 0 6px}.nowrap{white-space:nowrap}
table{border-collapse:collapse;margin:6px 0 12px}td,th{border:1px solid #d6d6d6;padding:3px 7px;text-align:left;vertical-align:top}
th{background:#f3f3f3}tr:nth-child(even) td{background:#fafafa}
.meta{color:#666}.muted{color:#777;font-size:12px}.mono{font-family:Consolas,Menlo,monospace;font-size:12px}
.cards{display:flex;flex-wrap:wrap;gap:10px;margin:10px 0}
.card{border:1px solid #ddd;border-radius:6px;padding:8px 14px;min-width:120px}
.card b{display:block;font-size:22px}
.badge{display:inline-block;border-radius:3px;padding:0 6px;font-size:12px;color:#fff;white-space:nowrap}
.safe{background:#2e8b57}.review{background:#b38f00}.risk{background:#e07b00}.violation{background:#d02020}
.waived{background:#888}
.ok{color:#2e8b57}.fail{color:#d02020}
.path{border:1px solid #e0e0e0;border-radius:6px;padding:8px 12px;margin:12px 0}
.path svg{max-width:100%;height:auto;border:1px solid #eee}
.black-box-instance{border:1px solid #ddd;border-radius:4px;margin:6px 0;padding:6px 10px}
.black-box-instance summary{cursor:pointer;font-weight:600}.black-box-instance ul{margin:6px 0 4px}
.black-box-clock{border-left:3px solid #ddd;padding:4px 10px;margin:8px 0}.black-box-clock h3{margin:0}
.black-box-instance:target,.black-box-clock:target,.black-box-connection:target td,.clock-definition:target td{background:#eaf3fb}
ol.steps li{margin:1px 0}.logic{color:#b04000}
table td.rel-async{background:#ffe0c0}table td.rel-unknown{background:#fff3b8}table td.rel-same{background:#e6e6e6}
table td.rel-sync{background:#d8f0d0}table td.rel-excl{background:#e2e2f8}
@media print{.path{break-inside:avoid}}
)";

std::string_view relClass(clock::ClockRelation r) {
    switch (r) {
        case clock::ClockRelation::Same: return "rel-same";
        case clock::ClockRelation::Synchronous: return "rel-sync";
        case clock::ClockRelation::Asynchronous: return "rel-async";
        case clock::ClockRelation::Exclusive: return "rel-excl";
        case clock::ClockRelation::Unknown: return "rel-unknown";
    }
    return "";
}

} // namespace

void writeHtmlReport(const AnalysisResult& r, std::ostream& o, const HtmlReportOptions& opt,
                     const AcceptanceResult* acceptance) {
    const auto registry = rules::RuleRegistry::standard();
    o << "<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"utf-8\">"
      << "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
      << "<title>OpenCDC report: " << esc(r.project.name) << "</title><style>" << kCss << "</style></head><body>\n";

    // ---- Header ----
    o << "<h1>CDC report: " << esc(r.project.name) << "</h1>\n<p class=\"meta\">OpenCDC Analyzer " << kVersionString
      << " &middot; analyzed " << esc(r.startedAtUtc) << " &middot; "
      << (r.elapsedSeconds < 1.0 ? fmt(r.elapsedSeconds * 1000.0, "%.0f") + " ms" : fmt(r.elapsedSeconds, "%.2f") + " s");
    if (!r.project.projectFile.empty())
        o << " &middot; <span class=\"mono\">" << esc(toUtf8(r.project.projectFile)) << "</span>";
    else if (!r.project.importedFrom.empty())
        o << " &middot; imported from <span class=\"mono\">" << esc(toUtf8(r.project.importedFrom)) << "</span>";
    o << "</p>\n";
    if (r.elaboration && !r.elaboration->topInstances.empty())
        o << "<p>Top: <b>" << esc(r.elaboration->topInstances.front().definition) << "</b>, "
          << r.elaboration->instanceCount << " instances, "
          << r.project.sources.size() + r.project.verilogLibraryFiles.size() << " source file(s), "
          << r.project.constraints.size() << " constraint file(s), " << r.project.waivers.size()
          << " waiver file(s).</p>\n";

    BlackBoxConnectionReview blackBoxReview;
    const auto fromBlackBox = [&r](const auto& row) {
        return r.cdc->nodes.at(row.source).kind == SourceKind::BlackBox;
    };
    if (r.cdc) {
        const auto& c = *r.cdc;
        indexBlackBoxConnections(blackBoxReview, c.skippedFromUnclockedSources | std::views::filter(fromBlackBox),
                                 kBlackBoxStorageAnchor, [&c](const auto& row) {
            return std::pair<std::string_view, std::string_view>{c.nodes.at(row.destination).name, row.pinName()};
        }, [&](const SkippedConnection& row, const auto& add) {
            const auto* capture = skippedRegisterCapture(r.clocks.get(), SourceKind::BlackBox,
                                                         c.nodes.at(row.destination), row);
            if (!capture)
                return;
            const auto& edges = capture->clocks;
            for (auto edge = edges.begin(); edge != edges.end(); ++edge) {
                if (edge->clock.valid() && edge->clock.index() < r.clocks->clocks.size() &&
                    std::ranges::find(edges.begin(), edge, edge->clock, &clock::ClockEdge::clock) == edge)
                    add(edge->clock);
            }
        }, static_cast<bool>(r.view));
        indexBlackBoxConnections(blackBoxReview, c.skippedToTimedOutputs | std::views::filter(fromBlackBox),
                                 kBlackBoxOutputAnchor, [](const auto& row) {
            return std::pair<std::string_view, std::string_view>{row.port, "timed output"};
        }, [&](const SkippedOutputConnection& row, const auto& add) {
            if (const auto clock = skippedOutputReferenceClock(r.clocks.get(), row))
                add(*clock);
        }, static_cast<bool>(r.view));
    }

    // ---- Summary ----
    o << "<h2 id=\"summary\">Summary</h2>\n<div class=\"cards\">";
    auto card = [&](const std::string& label, std::size_t n, const char* cls = "") {
        o << "<div class=\"card\"><b class=\"" << cls << "\">" << n << "</b>" << esc(label) << "</div>";
    };
    if (r.cdc) {
        card("CDC paths", r.cdc->paths.size());
        card("violation", r.pathsWithReviewStatus(AnalysisStatus::Violation), "fail");
        card("potential risk", r.pathsWithReviewStatus(AnalysisStatus::PotentialRisk));
        card("needs review", r.pathsWithReviewStatus(AnalysisStatus::NeedsReview));
        card("safe", r.pathsWithReviewStatus(AnalysisStatus::Safe), "ok");
        card("waived rule hits", r.waivedHits());
        if (!r.cdc->waivers.empty()) {
            const auto attention = static_cast<std::size_t>(std::ranges::count_if(
                r.cdc->waivers, [](const auto& w) { return rules::waiverState(w) != "active"; }));
            card("waivers to review (unused, expiring, expired)", attention, attention > 0 ? "fail" : "");
        }
        card("synchronizer structures", r.cdc->structures.size());
    }
    card("errors (HDL/constraints)", r.count(Severity::Error) + r.count(Severity::Fatal),
         r.count(Severity::Error) + r.count(Severity::Fatal) > 0 ? "fail" : "");
    card("warnings", r.count(Severity::Warning));
    o << "</div>\n";
    if (r.cdc)
        o << "<p>Review status includes unverified protocol conditions. Rule findings are listed independently.</p>\n";
    if (!r.cdc)
        o << "<p class=\"fail\"><b>CDC analysis did not run</b> &mdash; see the diagnostics below.</p>\n";
    o << "<p>Error-severity violations (not waived): <b>" << r.violations(Severity::Error)
      << "</b>; warning-severity violations: <b>" << r.violations(Severity::Warning) << "</b>.</p>\n";

    if (blackBoxReview.incomplete)
        o << "<p><a href=\"#black-box-incomplete-evidence\">" << blackBoxReview.incomplete << " of " << blackBoxReview.total
          << " skipped black-box connections have incomplete driver evidence</a>.</p>\n";

    // Compute the rendered paths once so early links cannot point at omitted rows.
    std::vector<const cdc::CdcPath*> shown;
    std::vector<bool> isShown;
    std::size_t attention = 0;
    if (r.cdc) {
        const auto& paths = r.cdc->paths;
        const bool limited = paths.size() > opt.maxPaths;
        isShown.resize(paths.size());
        for (std::size_t i = 0; i < paths.size(); ++i) {
            const auto& path = paths[i];
            if (limited && path.hits.empty() && path.reviewStatus() == AnalysisStatus::Safe)
                continue;
            ++attention;
            if (shown.size() < opt.maxPaths) {
                shown.push_back(&path);
                isShown[i] = true;
            }
        }
    }

    if (acceptance) {
        const bool passed = acceptance->passed();
        o << "<h2 id=\"strict-cdc\">Strict CDC</h2>\n<p><b class=\"" << (passed ? "ok" : "fail") << "\">"
          << (passed ? "Passed" : "Blocked") << "</b> &middot; Policy version " << AcceptanceResult::policyVersion
          << "</p>\n";
        if (!passed) {
            o << "<table><tr><th>Blocker code</th><th>Count</th><th>Reason</th><th>Details</th></tr>\n";
            for (const auto& finding : acceptance->blockers) {
                o << "<tr><td><code>" << esc(finding.code) << "</code></td><td>" << finding.count
                  << "</td><td>" << esc(finding.message) << "</td><td>";
                if (finding.matchesDiagnostic) {
                    const auto first = std::ranges::find_if(r.diagnostics, finding.matchesDiagnostic);
                    if (first != r.diagnostics.end())
                        o << "<a href=\"#diag-" << std::distance(r.diagnostics.begin(), first) << "\">First diagnostic</a>";
                }
                else if (finding.matchesPath) {
                    const auto first = std::ranges::find_if(shown, [&](const auto* path) {
                        return finding.matchesPath(*path);
                    });
                    if (first != shown.end())
                        o << "<a href=\"#p" << (*first)->id << "\">First matching path shown</a>";
                    else
                        o << "Matching paths omitted by the report limit";
                }
                else if (finding.matchesOutput && r.cdc) {
                    const auto& outputs = r.cdc->outputs;
                    const auto first = std::ranges::find_if(outputs, finding.matchesOutput);
                    if (first != outputs.end())
                        o << "<a href=\"#output-" << std::distance(outputs.begin(), first)
                          << "\">First unwaived output</a>";
                }
                using Section = AcceptanceFinding::Section;
                switch (finding.section) {
                    case Section::IncompleteStages:
                        o << "<a href=\"#first-incomplete-stage\">First incomplete stage</a>";
                        break;
                    case Section::UnsupportedRtl:
                        o << "<a href=\"#unsupported\">Unsupported RTL</a>";
                        if (r.cdc && !r.cdc->uncheckedModuleConnections.empty())
                            o << " · <a href=\"#unknown-module-boundaries\">Unknown module coverage</a>";
                        break;
                    case Section::UnresolvedRegisters:
                        o << "<a href=\"#unresolved-registers\">Unresolved registers</a>";
                        break;
                    case Section::SkippedSources:
                        o << "<a href=\"#skipped-sources\">Connections from unclocked sources</a>";
                        break;
                    case Section::SkippedDestinations:
                        o << "<a href=\"#skipped-destinations\">Connections to unclocked destinations</a>";
                        break;
                    case Section::SkippedOutputs:
                        o << "<a href=\"#skipped-timed-outputs\">Timed output connections without a source clock</a>";
                        break;
                    case Section::LoopCuts:
                        o << "<a href=\"#loop-cuts\">Combinational loop cuts</a>";
                        break;
                    case Section::None:
                        break;
                }
                o << "</td></tr>\n";
            }
            o << "</table>\n";
        }
    }

    // ---- Stages ----
    o << "<h2 id=\"stages\">Analysis stages</h2>\n<table><tr><th>Stage</th><th>Status</th><th>Time</th><th>Detail</th>"
         "</tr>\n";
    bool linkedIncomplete = false;
    for (const auto& s : r.stages) {
        o << "<tr";
        if (!linkedIncomplete && s.status != StageStatus::Completed) {
            o << " id=\"first-incomplete-stage\"";
            linkedIncomplete = true;
        }
        o << "><td>" << esc(s.name) << "</td><td>" << toString(s.status) << "</td><td class=\"nowrap\">"
          << fmt(s.seconds, "%.3f") << " s</td><td>" << esc(s.detail) << "</td></tr>\n";
    }
    o << "</table>\n";

    // ---- Clocks ----
    if (r.clocks) {
        const auto& cm = *r.clocks;
        o << "<h2 id=\"clocks\">Clocks</h2>\n<table><tr><th>Clock</th><th>Kind</th><th>Source</th>"
             "<th>Derived from</th><th>Period</th><th>Frequency</th><th>Registers</th>";
        if (!blackBoxReview.byClock.empty())
            o << "<th>Black-box skips</th>";
        o << "</tr>\n";
        for (std::size_t i = 0; i < cm.clocks.size(); ++i) {
            const auto& c = cm.clocks[i];
            const bool known = c.periodNs && *c.periodNs > 0;
            const auto id = clock::ClockId{static_cast<std::uint32_t>(i)};
            o << "<tr class=\"clock-definition\" id=\"" << clockDefinitionAnchor(id) << "\"><td>" << esc(c.name) << "</td><td>" << toString(c.kind) << "</td><td class=\"mono\">"
              << esc(c.sourceName);
            for (const auto& source : c.blackBoxSources) {
                o << "<br><span title=\"" << esc(loc(source.location)) << "\">Black-box source: " << esc(source.instance)
                  << " (" << esc(source.module) << ")";
                if (source.signalName != c.sourceName)
                    o << " &middot; " << esc(source.signalName);
                o << "</span>";
            }
            for (const auto& source : c.ambiguousBlackBoxSources)
                o << "<br><strong title=\"" << esc(loc(source.location)) << "\">Black-box driver unconfirmed</strong>"
                  << " &middot; " << esc(source.signalName);
            o << "</td><td>";
            if (c.master.valid() && c.master.index() < cm.clocks.size())
                clockDefinitionLink(o, cm, c.master);
            else
                o << "&ndash;";
            o << "</td><td>" << (known ? fmt(*c.periodNs, "%.4g") + " ns" : "&ndash;")
              << (c.periodRatio && !c.periodBasis.empty()
                      ? " <span class=\"muted\">= " + esc(c.periodBasis) + " &times; " + fmt(*c.periodRatio, "%.4g") +
                            "</span>"
                      : std::string())
              << "</td><td>"
              << (known ? fmt(1000.0 / *c.periodNs, "%.4g") + " MHz" : "&ndash;") << "</td><td>" << c.registers()
              << "</td>";
            if (!blackBoxReview.byClock.empty()) {
                o << "<td>";
                if (const auto review = blackBoxReview.byClock.find(id); review == blackBoxReview.byClock.end())
                    o << "&ndash;";
                else
                    blackBoxReviewLink(o, review->second, blackBoxClockAnchor(id));
                o << "</td>";
            }
            o << "</tr>\n";
        }
        o << "</table>\n";
        if (r.design)
            unresolvedClockDetails(o, *r.design, cm);
        const auto delayTable = [&](std::string_view id, std::string_view title, const auto& limits) {
            if (limits.empty())
                return;
            o << "<h3 id=\"" << id << "\">" << title << "</h3>\n"
              << "<table><tr><th>Scope</th><th>From</th><th>To</th><th>Limit</th>"
                 "<th>Value source</th><th>Location</th></tr>\n";
            for (const auto& limit : limits) {
                o << "<tr><td>" << (limit.clockScope ? "Clock" : "Path")
                  << (limit.clockInclusive ? " (clock-inclusive)" : "")
                  << (limit.boundary == constraints::TimingBoundary::ConfigurationClock ? " (configuration clock)" : "")
                  << (limit.boundary == constraints::TimingBoundary::PhyReset ? " (PHY reset)" : "")
                  << "</td><td class=\"mono\">"
                  << esc(limit.from.empty() ? "Any" : limit.from) << "</td><td class=\"mono\">"
                  << esc(limit.to.empty() ? "Any" : limit.to) << "</td><td>"
                  << (limit.value ? esc(clock::formatDelayValue(limit)) : "Unresolved")
                  << "</td><td>" << (limit.deferred ? "Tcl expression" : "Literal")
                  << "</td><td class=\"mono\">" << esc(toString(limit.location)) << "</td></tr>\n";
            }
            o << "</table>\n";
        };
        delayTable("max-delay-limits", "Max-delay limits", cm.maxDelayLimits);
        delayTable("min-delay-limits", "Min-delay limits", cm.minDelayLimits);
        if (!cm.multicyclePaths.empty()) {
            o << "<h3 id=\"multicycle-paths\">Multicycle path declarations</h3>\n"
                 "<table><tr><th>Cycles</th><th>Check</th><th>Reference</th><th>Transition</th>"
                 "<th>Selectors</th><th>Selector status</th><th>Location</th></tr>\n";
            for (const auto& path : cm.multicyclePaths) {
                o << "<tr><td>" << path.cycles << "</td><td>" << (path.hold ? "Hold" : "Setup") << "</td><td>"
                  << (path.start ? "Start" : "End") << "</td><td>" << esc(path.transition.empty() ? "both" : path.transition)
                  << "</td><td class=\"mono\">";
                if (path.selectors.empty())
                    o << "All paths";
                for (const auto& selector : path.selectors) {
                    o << esc(selector.option) << " " << esc(selector.selection);
                    if (!selector.clocks.empty()) {
                        o << " &rarr; ";
                        for (std::size_t i = 0; i < selector.clocks.size(); ++i) {
                            if (i > 0)
                                o << ", ";
                            o << esc(selector.clocks[i]);
                        }
                    }
                    o << "<br>";
                }
                o << "</td><td>" << (path.matched ? "Matched" : "Unresolved")
                  << "</td><td class=\"mono\">" << esc(toString(path.location));
                if (!path.scope.empty())
                    o << "<br>" << esc(path.scope);
                o << "</td></tr>\n";
            }
            o << "</table>\n";
        }
        std::size_t unknownPairs = 0;
        if (cm.clocks.size() > 1) {
            o << "<table><caption>Clock relations from row (launch) to column (capture)</caption><tr><th></th>";
            for (const auto& c : cm.clocks)
                o << "<th>" << esc(c.name) << "</th>";
            o << "</tr>\n";
            for (std::size_t i = 0; i < cm.clocks.size(); ++i) {
                o << "<tr><th>" << esc(cm.clocks[i].name) << "</th>";
                for (std::size_t j = 0; j < cm.clocks.size(); ++j) {
                    const clock::ClockId a{static_cast<std::uint32_t>(i)}, b{static_cast<std::uint32_t>(j)};
                    const auto rel = cm.relation(a, b);
                    if (i < j && (rel == clock::ClockRelation::Unknown ||
                                  cm.relation(b, a) == clock::ClockRelation::Unknown))
                        ++unknownPairs;
                    const auto reason = i == j ? std::string_view{} : std::string_view(cm.reason(a, b));
                    o << "<td class=\"" << relClass(rel) << "\" title=\"" << esc(reason) << "\">"
                      << toString(rel) << "</td>";
                }
                o << "</tr>\n";
            }
            o << "</table>\n";
        }
        // ---- Unknown relations and the constraints that would resolve them ----
        const auto sug = suggestConstraints(r);
        if (unknownPairs != 0 || sug.clocks > 0 || sug.withheldClockNames != 0 || sug.withheldClockTargets != 0) {
            o << "<h2 id=\"unknown\">Unknown clock relations and suggested constraints</h2>\n";
            if (unknownPairs != 0) {
                o << "<p>" << unknownPairs
                  << " clock pair(s) have an unknown relation; crossings between them are analyzed as asynchronous "
                     "and flagged for review (CDC-010).</p>\n<table><tr><th>Clocks</th><th>Reason</th></tr>\n";
                for (std::size_t i = 0; i < cm.clocks.size(); ++i)
                    for (std::size_t j = i + 1; j < cm.clocks.size(); ++j) {
                        const clock::ClockId a{static_cast<std::uint32_t>(i)}, b{static_cast<std::uint32_t>(j)};
                        const bool forward = cm.relation(a, b) == clock::ClockRelation::Unknown;
                        const bool reverse = cm.relation(b, a) == clock::ClockRelation::Unknown;
                        if (!forward && !reverse)
                            continue;
                        const auto launch = forward ? a : b;
                        const auto capture = forward ? b : a;
                        o << "<tr><td>" << esc(cm.clock(launch).name)
                          << (forward && reverse ? " &lt;-&gt; " : " -&gt; ") << esc(cm.clock(capture).name)
                          << "</td><td>" << esc(cm.reason(launch, capture)) << "</td></tr>\n";
                    }
                o << "</table>\n";
            }
            o << "<p>Suggested changes to the clock model (also written by "
                 "<code>opencdc analyze --suggest-sdc</code>). Review every TODO and VERIFY before using them.</p>\n"
              << "<pre class=\"mono\">" << esc(sug.text) << "</pre>\n";
        }
    }

    if (r.cdc) {
        const auto& c = *r.cdc;
        auto blackBoxSources = c.skippedFromUnclockedSources | std::views::filter(fromBlackBox);
        auto blackBoxOutputs = c.skippedToTimedOutputs | std::views::filter(fromBlackBox);
        uncheckedModuleDetails(o, c.uncheckedModuleConnections, !blackBoxSources.empty(), !blackBoxOutputs.empty(),
                               blackBoxReview.byInstance);
        blackBoxIncompleteDetails(o, blackBoxReview);
        if (r.view)
            blackBoxInstanceDetails(o, *r.view, blackBoxReview.byInstance);
        if (r.clocks)
            blackBoxClockDetails(o, *r.clocks, blackBoxReview.byClock);
        skippedClockDetails(o, c, blackBoxSources, r.view.get(), r.clocks.get(),
                            "skipped-black-box-sources", "Skipped storage connections from black-box outputs",
                            kBlackBoxStorageAnchor);
        skippedOutputDetails(o, c, blackBoxOutputs, "skipped-black-box-timed-outputs",
                             "Skipped timed outputs driven by black boxes", r.clocks.get(), r.view.get(), kBlackBoxOutputAnchor);
        if (r.view)
            loopCutDetails(o, *r.view, c.combinationalLoopCuts);
        skippedClockDetails(o, c, c.skippedFromUnclockedSources, r.view.get(), r.clocks.get(),
                            "skipped-sources", "Connections from unclocked sources");
        skippedClockDetails(o, c, c.skippedToUnclockedDestinations, r.view.get(), r.clocks.get(),
                            "skipped-destinations", "Connections to unclocked destinations");
        skippedOutputDetails(o, c, c.skippedToTimedOutputs, "skipped-timed-outputs",
                             "Timed output connections without a source clock", r.clocks.get());
        // ---- Rules ----
        std::map<std::string, std::pair<std::size_t, std::size_t>> perRule; // open, waived
        for (const auto& p : c.paths)
            for (const auto& h : p.hits)
                (h.waiver.empty() ? perRule[h.ruleId].first : perRule[h.ruleId].second)++;
        o << "<h2 id=\"rules\">Rules</h2>\n<table><tr><th>Rule</th><th>Title</th><th>Severity</th><th>Hits</th>"
             "<th>Waived</th></tr>\n";
        for (const auto& rule : registry.rules()) {
            const auto& m = rule->meta();
            const auto& n = perRule[m.id];
            o << "<tr><td>" << esc(m.id) << "</td><td>" << esc(m.title) << "</td><td>" << toString(m.defaultSeverity)
              << "</td><td>" << n.first << "</td><td>" << n.second << "</td></tr>\n";
        }
        o << "</table>\n";

        // ---- Clock pairs ----
        if (const auto pairs = summarizeClockPairsForReview(c); !pairs.empty()) {
            o << "<h2 id=\"pairs\">Crossings by clock pair</h2>\n<table><tr><th>Source clock</th>"
                 "<th>Dest. clock</th><th>Relation</th><th>Paths</th><th>Synchronized</th><th>Violations</th>"
                 "<th>Potential risk</th><th>Needs review</th></tr>\n";
            for (const auto& cp : pairs)
                o << "<tr><td>" << esc(cp.srcClock) << "</td><td>" << esc(cp.dstClock) << "</td><td>"
                  << esc(cp.relation) << "</td><td>" << cp.paths << "</td><td>" << cp.synchronized << "</td><td>"
                  << cp.violations << "</td><td>" << cp.potentialRisk << "</td><td>" << cp.needsReview
                  << "</td></tr>\n";
            o << "</table>\n";
        }

        // ---- Paths table ----
        // Large designs: only the paths that need attention are listed.
        if (c.paths.size() > opt.maxPaths) {
            o << "<p class=\"meta\" id=\"limited\">" << c.paths.size() << " paths exceed the report limit of "
              << opt.maxPaths << ": only the " << shown.size() << " of " << attention
              << " path(s) with rule hits or a status other than safe are listed. The CSV and JSON outputs "
                 "contain every path.</p>\n";
        }
        auto pathRef = [&](std::size_t id) {
            return id < isShown.size() && isShown[id]
                       ? "<a href=\"#p" + std::to_string(id) + "\">#" + std::to_string(id) + "</a> "
                       : "#" + std::to_string(id) + " ";
        };
        o << "<h2 id=\"paths\">CDC paths</h2>\n<table><tr><th>#</th><th>Status</th><th>Source clock</th>"
             "<th>Dest. clock</th><th>Source</th><th>Destination</th><th>Width</th><th>Synchronizer</th>"
             "<th>Rules</th><th>Timing exception</th></tr>\n";
        for (const auto* pp : shown) {
            const auto& p = *pp;
            std::string rulesText;
            for (const auto& h : p.hits)
                rulesText += (rulesText.empty() ? "" : " ") + h.ruleId + (h.waiver.empty() ? "" : "&#8224;");
            o << "<tr><td><a href=\"#p" << p.id << "\">" << p.id << "</a></td><td>" << badge(p.reviewStatus(), p.waived && p.reviewStatus() == AnalysisStatus::Safe)
              << "</td><td>" << esc(p.srcClockName) << "</td><td>" << esc(p.dstClockName) << "</td><td class=\"mono\">"
              << esc(p.srcName) << "</td><td class=\"mono\">" << esc(p.dstName)
              << (p.pin == Pin::Data ? "" : " (" + std::string(toString(p.pin)) + ")") << "</td><td>" << p.width
              << "</td><td>" << toString(p.syncType) << " / " << toString(p.syncStatus) << "</td><td>" << rulesText
              << "</td><td class=\"mono\">" << esc(shortException(p)) << "</td></tr>\n";
        }
        o << "</table>\n<p class=\"meta\">&#8224; waived. Timing exception: a set_false_path / set_max_delay of "
             "the constraints covers the crossing (declared quasi-static by the designer); the crossing is still "
             "checked.</p>\n";

        // ---- Structures ----
        if (!c.structures.empty()) {
            o << "<h2 id=\"structures\">Synchronizer structures</h2>\n<table><tr><th>#</th><th>Type</th><th>Name</th>"
                 "<th>Clocks</th><th>Status</th><th>Paths</th><th>Notes</th></tr>\n";
            for (const auto& s : c.structures) {
                if (!std::ranges::any_of(s.paths, [&](std::size_t id) { return id < isShown.size() && isShown[id]; }))
                    continue;
                o << "<tr><td>S" << s.id << "</td><td>" << toString(s.type) << "</td><td class=\"mono\">" << esc(s.name)
                  << "</td><td>" << esc(s.srcClock) << " &rarr; " << esc(s.dstClock) << "</td><td>"
                  << toString(s.status) << "</td><td>";
                for (const auto id : s.paths)
                    o << pathRef(id);
                o << "</td><td>";
                for (const auto& n : s.notes)
                    o << esc(n) << "<br>";
                o << "</td></tr>\n";
            }
            o << "</table>\n";
        }

        // ---- Output ports (set_output_delay) ----
        if (!c.outputs.empty()) {
            o << "<h2 id=\"outputs\">Output ports driven asynchronously to their output delay clock</h2>\n"
                 "<table><tr><th>Ports</th><th>Output clock</th><th>Drivers</th><th>Driver clock</th>"
                 "<th>Relation</th><th>Constraint</th><th>Fingerprint</th><th>Waiver</th></tr>\n";
            for (std::size_t i = 0; i < c.outputs.size(); ++i) {
                const auto& oc = c.outputs[i];
                o << "<tr id=\"output-" << i << "\"><td class=\"mono\">";
                for (const auto& p : oc.ports)
                    o << esc(p) << "<br>";
                o << "</td><td>" << esc(oc.outClock) << "</td><td class=\"mono\">";
                for (const auto& s : oc.sources)
                    o << esc(s) << "<br>";
                o << "</td><td>" << esc(oc.srcClock) << "</td><td>" << clock::toString(oc.relation) << "</td><td>"
                  << esc(toString(oc.loc)) << "</td><td class=\"mono\">"
                  << (oc.fingerprintVerified ? esc(oc.fingerprint) : "Unverified dependencies")
                  << "</td><td>" << esc(oc.waiver) << "</td></tr>\n";
            }
            o << "</table>\n";
        }

        // ---- Path details ----
        o << "<h2 id=\"details\">Path details</h2>\n";
        const bool drawSchematics = opt.schematics && shown.size() <= opt.maxSchematics;
        if (opt.schematics && !drawSchematics)
            o << "<p class=\"meta\">Schematics are left out: " << shown.size() << " paths exceed the limit of "
              << opt.maxSchematics << ".</p>\n";
        std::optional<schematic::SchematicFactory> factory;
        std::optional<schematic::SvgRenderer> renderer;
        if (drawSchematics && !shown.empty()) {
            factory.emplace(c);
            renderer.emplace(c);
        }
        for (const auto* pp : shown) {
            const auto& p = *pp;
            o << "<div class=\"path\" id=\"p" << p.id << "\"><h3>#" << p.id << " " << badge(p.reviewStatus(), p.waived && p.reviewStatus() == AnalysisStatus::Safe) << " "
              << esc(p.srcName) << " &rarr; " << esc(p.dstName) << "</h3>\n<table>";
            auto row = [&](const char* k, const std::string& v) { o << "<tr><th>" << k << "</th><td>" << v << "</td></tr>"; };
            const auto reasons = pathReviewReasons(c, p);
            if (!reasons.empty()) {
                std::string explanation;
                for (const auto& reason : reasons)
                    explanation += "<p>" + esc(reason) + "</p>";
                row("Review reasons", explanation);
                row("Rule checks", esc(ruleCheckSummary(p)));
            }
            row("Clocks", esc(p.srcClockName) + " &rarr; " + esc(p.dstClockName) + " (" +
                              std::string(clock::toString(p.relation)) + ")");
            row("Source", "<span class=\"mono\">" + esc(p.srcName) + "</span> " + esc(loc(p.srcLoc)));
            row("Destination", "<span class=\"mono\">" + esc(p.dstName) + "</span> " + esc(loc(p.dstLoc)));
            row("Pin / width / class", std::string(toString(p.pin)) + " / " + std::to_string(p.width) + " / " +
                                           std::string(toString(p.cls)));
            if (p.groupSize > 1) {
                std::string members;
                for (const auto& m : p.groupMembers)
                    members += esc(m) + " ";
                row("Grouped registers", std::to_string(p.groupSize) + ": <span class=\"mono\">" + members + "</span>");
            }
            row("Synchronizer", std::string(toString(p.syncType)) + (p.syncStages ? ", " + std::to_string(p.syncStages) + " stage(s)" : "") +
                                    " &mdash; <b>" + std::string(toString(p.syncStatus)) + "</b>");
            if (const auto* output = c.observedOutputFor(p)) {
                const auto endpoint = [](const auto& port) {
                    return esc(port.name) + " · " + esc(cdc::outputConnectionLabel(port.connection)) +
                           " " + esc(loc(port.loc));
                };
                row("Earliest observed output", endpoint(*output));
                row("Output sampling", esc(outputSamplingSummary(*output, p, r.project.options.minSyncStages)));
                const auto& stage = output->stages.back();
                row("Observed register", esc(stage.name) +
                    (stage.node < c.nodes.size() ? " " + esc(loc(c.nodes[stage.node].loc)) : ""));
                if (!output->otherOutputs.empty()) {
                    std::string ports;
                    for (const auto& port : output->otherOutputs)
                        ports += endpoint(port) + "<br>";
                    if (output->outputsOmitted)
                        ports += "<b>More output bits omitted.</b>";
                    row("Other outputs from this register bit", ports);
                }
                row("Output evidence scope", "One earliest register bit is shown. External interface timing is not verified.");
            }
            if (const auto* control = c.qualifierControlFor(p)) {
                std::string dependencies = "Register-input dependencies; protocol timing not verified.<ul>";
                for (const auto& link : control->dependencies)
                    dependencies += "<li>" + esc(link.source.name) + " [" + esc(link.source.clock) + "] &rarr; " +
                                    esc(link.target.name) + "." + std::string(toString(link.pin)) + " [" +
                                    esc(link.target.clock) + "] (" +
                                    (link.direct ? (link.inverted ? "inverted wire" : "wire")
                                                 : "through combinational logic; other inputs omitted") + ")</li>";
                dependencies += "</ul>";
                if (!control->complete)
                    dependencies += "<b>Control trace incomplete: bounded dependency examples only.</b>";
                row("Qualifier control dependencies", dependencies);
            }
            if (p.structure < c.structures.size())
                row("Structure", "S" + std::to_string(p.structure) + " " +
                                     std::string(toString(c.structures[p.structure].type)));
            if (!p.timingException.empty())
                row("Timing exception", "<span class=\"mono\">" + esc(p.timingException) + "</span>");
            row("Fingerprint", "<span class=\"mono\">" + esc(p.fingerprint) + "</span>");
            o << "</table>\n<ol class=\"steps\">";
            for (const auto& s : p.steps) {
                const bool logic = s.kind.starts_with("logic:");
                o << "<li" << (logic ? " class=\"logic\"" : "") << "><span class=\"mono\">" << esc(s.name) << "</span> <i>("
                  << esc(logic ? s.kind.substr(6) : s.kind) << ")</i> <span class=\"meta\">" << esc(loc(s.loc))
                  << "</span></li>";
            }
            o << "</ol>\n";
            if (!p.conditions.empty()) {
                o << "<ul>";
                for (const auto& cd : p.conditions)
                    o << "<li class=\"" << (cd.satisfied ? "ok" : "fail") << "\">" << (cd.satisfied ? "&#10004; " : "&#10008; ")
                      << esc(cd.text) << "</li>";
                o << "</ul>\n";
            }
            for (const auto& u : p.unverified)
                o << "<p><b>Not verified statically:</b> " << esc(u) << "</p>\n";
            for (const auto& n : p.notes)
                o << "<p class=\"meta\">" << esc(n) << "</p>\n";
            for (const auto& h : p.hits) {
                o << "<p><b>" << esc(h.ruleId) << "</b> " << toString(h.severity) << " "
                  << badge(h.status, !h.waiver.empty()) << " " << esc(h.message);
                if (!h.waiver.empty())
                    for (const auto& w : c.waivers)
                        if (w.id == h.waiver)
                            o << "<br><i>Waived by " << esc(w.id) << ": " << esc(w.reason) << "</i>";
                if (const auto* rule = registry.find(h.ruleId))
                    o << "<br><span class=\"meta\">Fix: " << esc(rule->meta().fixSuggestion) << "</span>";
                o << "</p>\n";
            }
            if (factory) {
                auto s = factory->build(p.id);
                schematic::layout(s);
                o << renderer->render(s);
            }
            o << "</div>\n";
        }

        // ---- Waivers ----
        o << "<h2 id=\"waivers\">Waivers</h2>\n";
        if (c.waivers.empty()) {
            o << "<p>No waivers.</p>\n";
        }
        else {
            std::map<std::string, std::size_t, std::less<>> states;
            for (const auto& w : c.waivers)
                ++states[std::string(rules::waiverState(w))];
            o << "<p>" << c.waivers.size() << " waiver(s): " << states["active"] << " active, " << states["expiring"]
              << " expiring, <span class=\"" << (states["unused"] > 0 ? "fail" : "") << "\">" << states["unused"]
              << " unused</span>, <span class=\"" << (states["expired"] > 0 ? "fail" : "") << "\">"
              << states["expired"]
              << " expired</span>. Unused waivers match nothing (stale or too narrow); expired ones are not "
                 "applied.</p>\n";
            o << "<table><tr><th>Id</th><th>State</th><th>Rule</th><th>Selectors</th><th>Reason</th><th>Author</th>"
                 "<th>Expires</th><th>Hits covered</th><th>Defined at</th></tr>\n";
            for (const auto& w : c.waivers) {
                const std::string_view state = rules::waiverState(w);
                std::string sel;
                if (!w.fingerprint.empty())
                    sel += "fingerprint=" + esc(w.fingerprint) + "<br>";
                if (!w.source.empty())
                    sel += "source=" + esc(w.source) + "<br>";
                if (!w.destination.empty())
                    sel += "destination=" + esc(w.destination) + "<br>";
                if (!w.timingException.empty())
                    sel += "timingException=" + esc(w.timingException);
                o << "<tr><td>" << esc(w.id) << "</td><td" << (state == "active" ? "" : " class=\"fail\"") << ">"
                  << state << "</td><td>" << esc(w.rule) << "</td><td class=\"mono\">" << sel
                  << "</td><td>" << esc(w.reason) << "</td><td>" << esc(w.author) << "</td><td>" << esc(w.expires)
                  << (w.expired ? " <b class=\"fail\">expired</b>" : "")
                  << (w.expiresInDays >= 0
                          ? " <b class=\"fail\">expires " +
                                (w.expiresInDays == 0 ? std::string("today") : "in " + std::to_string(w.expiresInDays) + " day(s)") +
                                "</b>"
                          : std::string())
                  << "</td><td>" << w.uses
                  << (w.uses == 0 && !w.expired ? " <b class=\"fail\">unused</b>" : "") << "</td><td>" << esc(loc(w.loc))
                  << "</td></tr>\n";
            }
            o << "</table>\n";
        }
    }

    // ---- Diagnostics ----
    o << "<h2 id=\"diagnostics\">Diagnostics</h2>\n";
    if (r.diagnostics.empty()) {
        o << "<p>None.</p>\n";
    }
    else {
        o << "<table><tr><th>Severity</th><th>Code</th><th>Message</th><th>Location</th></tr>\n";
        for (std::size_t i = 0; i < r.diagnostics.size(); ++i) {
            const auto& d = r.diagnostics[i];
            o << "<tr id=\"diag-" << i << "\"><td>" << toString(d.severity) << "</td><td>" << esc(d.code)
              << "</td><td>" << esc(d.message);
            for (const auto& note : d.notes)
                o << "<br><span class=\"meta\">" << esc(note) << "</span>";
            o << "</td><td>" << esc(loc(d.location)) << "</td></tr>\n";
        }
        o << "</table>\n";
    }

    // ---- Not analyzed ----
    if (r.design) {
        o << "<h2 id=\"unsupported\">Not analyzed / approximated</h2>\n";
        if (r.design->unsupported.empty()) {
            o << "<p>All constructs were modelled.</p>\n";
        }
        else {
            o << "<table><tr><th>Code</th><th>Module</th><th>What</th><th>Location</th></tr>\n";
            for (const auto& u : r.design->unsupported)
                o << "<tr><td>" << esc(u.code) << "</td><td>" << esc(u.module) << "</td><td>" << esc(u.what)
                  << "</td><td>" << esc(loc(u.loc)) << "</td></tr>\n";
            o << "</table>\n";
        }
    }
    o << "<p class=\"meta\">Generated by OpenCDC Analyzer " << kVersionString << ".</p>\n</body></html>\n";
}

std::string toHtmlReport(const AnalysisResult& r, const HtmlReportOptions& opt, const AcceptanceResult* acceptance) {
    std::ostringstream out;
    writeHtmlReport(r, out, opt, acceptance);
    return std::move(out).str();
}

// ============================================================================
// CSV
// ============================================================================

namespace {

class Csv {
public:
    explicit Csv(std::ostream& out) : out_(out), pending_("\xEF\xBB\xBF") {
        pending_.reserve(kChunkBytes);
    }

    Csv& field(std::string_view value) {
        if (!first_)
            pending_.push_back(',');
        first_ = false;
        const bool quote = value.find_first_of(",\"\r\n") != std::string_view::npos ||
                           (!value.empty() && (value.front() == ' ' || value.back() == ' '));
        if (!quote) {
            pending_.append(value);
            return *this;
        }
        pending_.push_back('"');
        for (auto quoteAt = value.find('"'); quoteAt != std::string_view::npos; quoteAt = value.find('"')) {
            pending_.append(value.substr(0, quoteAt));
            pending_.append("\"\"");
            value.remove_prefix(quoteAt + 1);
        }
        pending_.append(value);
        pending_.push_back('"');
        return *this;
    }
    Csv& field(std::size_t value) { return field(std::to_string(value)); }
    void endRow() {
        pending_.append("\r\n");
        first_ = true;
        if (pending_.size() >= kChunkBytes)
            finish();
    }

    void finish() {
        if (pending_.empty())
            return;
        out_.write(pending_.data(), static_cast<std::streamsize>(pending_.size()));
        pending_.clear();
    }

private:
    static constexpr std::size_t kChunkBytes = 64 * 1024;
    std::ostream& out_;
    std::string pending_;
    bool first_ = true;
};

} // namespace

/// "set_false_path (/a/b/sys_top.sdc:34)" -> "set_false_path sys_top.sdc:34"
static std::string shortExceptionClause(std::string_view e) {
    const auto open = e.find(" (");
    if (open == std::string_view::npos || e.back() != ')')
        return std::string(e);
    auto where = e.substr(open + 2, e.size() - open - 3);
    if (const auto slash = where.find_last_of("/\\"); slash != std::string::npos)
        where.remove_prefix(slash + 1);
    return std::string(e.substr(0, open)) + " " + std::string(where);
}

std::string shortException(const cdc::CdcPath& path) {
    const auto [first, second] = path.timingExceptionClauses();
    std::string text = shortExceptionClause(first);
    if (!second.empty()) {
        text += cdc::CdcPath::timingExceptionJoin;
        text += shortExceptionClause(second);
    }
    return text;
}

namespace {

void writePathsCsv(const AnalysisResult& r, std::ostream& out) {
    Csv csv(out);
    for (const char* h : {"id", "status", "waived", "source_clock", "destination_clock", "relation", "source",
                          "destination", "pin", "width", "class", "sync_type", "sync_stages", "sync_status", "rules",
                          "waived_rules", "structure", "group_size", "fingerprint", "source_file", "source_line",
                          "destination_file", "destination_line", "timing_exception"})
        csv.field(h);
    csv.endRow();
    if (!r.cdc) {
        csv.finish();
        return;
    }
    for (const auto& p : r.cdc->paths) {
        std::string open, waived;
        for (const auto& h : p.hits) {
            std::string& list = h.waiver.empty() ? open : waived;
            list += (list.empty() ? "" : ";") + h.ruleId;
        }
        csv.field(p.id)
            .field(toString(p.status))
            .field(p.waived ? "yes" : "no")
            .field(p.srcClockName)
            .field(p.dstClockName)
            .field(clock::toString(p.relation))
            .field(p.srcName)
            .field(p.dstName)
            .field(toString(p.pin))
            .field(std::size_t{p.width})
            .field(toString(p.cls))
            .field(toString(p.syncType))
            .field(std::size_t{p.syncStages})
            .field(toString(p.syncStatus))
            .field(open)
            .field(waived)
            .field(p.structure < r.cdc->structures.size() ? "S" + std::to_string(p.structure) : std::string())
            .field(p.groupSize)
            .field(p.fingerprint)
            .field(p.srcLoc.file)
            .field(std::size_t{p.srcLoc.line})
            .field(p.dstLoc.file)
            .field(std::size_t{p.dstLoc.line})
            .field(p.timingException);
        csv.endRow();
    }
    csv.finish();
}

void writeViolationsCsv(const AnalysisResult& r, std::ostream& out) {
    Csv csv(out);
    for (const char* h : {"path_id", "rule", "severity", "status", "waiver", "message", "source", "destination",
                          "source_clock", "destination_clock", "destination_file", "destination_line", "fingerprint"})
        csv.field(h);
    csv.endRow();
    if (!r.cdc) {
        csv.finish();
        return;
    }
    for (const auto& p : r.cdc->paths)
        for (const auto& h : p.hits) {
            csv.field(p.id)
                .field(h.ruleId)
                .field(toString(h.severity))
                .field(toString(h.status))
                .field(h.waiver)
                .field(h.message)
                .field(p.srcName)
                .field(p.dstName)
                .field(p.srcClockName)
                .field(p.dstClockName)
                .field(p.dstLoc.file)
                .field(std::size_t{p.dstLoc.line})
                .field(p.fingerprint);
            csv.endRow();
        }
    csv.finish();
}

void writeWaiversCsv(const AnalysisResult& r, std::ostream& out) {
    Csv csv(out);
    for (const char* h : {"id", "state", "uses", "rule", "fingerprint", "source", "destination", "reason", "author",
                          "expires", "expires_in_days", "file", "line", "timing_exception"})
        csv.field(h);
    csv.endRow();
    if (!r.cdc) {
        csv.finish();
        return;
    }
    for (const auto& w : r.cdc->waivers) {
        csv.field(w.id)
            .field(std::string(rules::waiverState(w)))
            .field(w.uses)
            .field(w.rule)
            .field(w.fingerprint)
            .field(w.source)
            .field(w.destination)
            .field(w.reason)
            .field(w.author)
            .field(w.expires)
            .field(w.expiresInDays >= 0 ? std::to_string(w.expiresInDays) : std::string())
            .field(w.loc.file)
            .field(std::size_t{w.loc.line})
            .field(w.timingException);
        csv.endRow();
    }
    csv.finish();
}

void writeOutputsCsv(const AnalysisResult& r, std::ostream& out) {
    Csv csv(out);
    for (const char* h : {"ports", "drivers", "driver_clock", "output_delay_clock", "relation", "waiver", "fingerprint",
                          "constraint_file", "constraint_line"})
        csv.field(h);
    csv.endRow();
    if (!r.cdc) {
        csv.finish();
        return;
    }
    auto joined = [](const std::vector<std::string>& v) {
        std::string t;
        for (const auto& s : v)
            t += (t.empty() ? "" : ";") + s;
        return t;
    };
    for (const auto& o : r.cdc->outputs) {
        csv.field(joined(o.ports))
            .field(joined(o.sources))
            .field(o.srcClock)
            .field(o.outClock)
            .field(clock::toString(o.relation))
            .field(o.waiver)
            .field(o.fingerprint)
            .field(o.loc.file)
            .field(std::size_t{o.loc.line});
        csv.endRow();
    }
    csv.finish();
}

#if defined(__APPLE__)
std::string csvBlackBoxDrivers(const AnalysisResult& result,
                               const std::optional<BlackBoxDriverEvidence>& evidence) {
    if (!evidence)
        return {};
    std::string text;
    for (const auto& driver : evidence->drivers) {
        if (!text.empty())
            text += "\n";
        if (result.view) {
            const auto info = blackBoxDriverInfo(*result.view, driver);
            text += info.instance + " (" + std::string(info.module) + ") at " + loc(info.location);
        }
        else {
            text += "parent=" + std::to_string(driver.parent.value) + ", child=" + std::to_string(driver.child);
        }
    }
    return text;
}

void writeSkippedConnectionsCsv(const AnalysisResult& result, std::ostream& out) {
    Csv csv(out);
    for (const char* header : {"category", "source", "source_kind", "destination", "destination_kind", "input",
                              "missing_clock", "capture_or_reference_clock", "unverified_checks", "source_location",
                              "destination_location", "constraint_location", "black_box_drivers", "driver_evidence",
                              "coverage_note"})
        csv.field(header);
    csv.endRow();
    if (result.cdc) {
        const auto& cdc = *result.cdc;
        const auto evidenceName = [](SourceKind kind, const auto& evidence) {
            return kind != SourceKind::BlackBox ? "not applicable"
                : hasCompleteBlackBoxDriverEvidence(evidence) ? "complete" : "incomplete";
        };
        const auto storage = [&](const auto& rows, const char* category) {
            for (const auto& row : rows) {
                const auto& source = cdc.nodes.at(row.source);
                const auto& destination = cdc.nodes.at(row.destination);
                std::string capture;
                if (const auto* clocking = skippedRegisterCapture(result.clocks.get(), source.kind, destination, row))
                    capture = skippedCaptureClocks(*result.clocks, *clocking);
                csv.field(category).field(skippedSourceName(result.view.get(), source, row)).field(toString(source.kind))
                    .field(destination.name).field(toString(destination.kind)).field(row.pinName())
                    .field(toString(row.missingClock)).field(capture).field("CDC dependency")
                    .field(loc(source.loc)).field(loc(destination.loc)).field("")
                    .field(csvBlackBoxDrivers(result, row.blackBoxDrivers)).field(evidenceName(source.kind, row.blackBoxDrivers))
                    .field("Not checked: " + skippedClockReason(result.clocks.get(), source, &destination, row.missingClock));
                csv.endRow();
            }
        };
        storage(cdc.skippedFromUnclockedSources, "unclocked source");
        storage(cdc.skippedToUnclockedDestinations, "unclocked destination");
        for (const auto& row : cdc.skippedToTimedOutputs) {
            const auto& source = cdc.nodes.at(row.source);
            csv.field("timed output").field(source.name).field(toString(source.kind)).field(row.port).field("output port")
                .field("").field("source").field(row.clock + " (" + std::string(row.edgeName()) + ")")
                .field(row.checksName()).field(loc(source.loc)).field(loc(row.portLocation)).field(loc(row.constraintLocation))
                .field(csvBlackBoxDrivers(result, row.blackBoxDrivers)).field(evidenceName(source.kind, row.blackBoxDrivers))
                .field("Not checked: " + skippedClockReason(result.clocks.get(), source, nullptr, MissingClock::Source));
            csv.endRow();
        }
    }
    csv.finish();
}

void writeUnknownModuleBoundariesCsv(const AnalysisResult& result, std::ostream& out) {
    Csv csv(out);
    for (const char* header : {"instance", "module", "port", "connected_signal", "location", "coverage_note"})
        csv.field(header);
    csv.endRow();
    if (result.cdc)
        for (const auto& row : result.cdc->uncheckedModuleConnections) {
            csv.field(row.instance).field(row.module).field(row.port).field(row.signal).field(loc(row.location))
                .field("Internal paths and crossings through this black box were not checked");
            csv.endRow();
        }
    csv.finish();
}
#endif

std::string csvText(const AnalysisResult& result, void (*write)(const AnalysisResult&, std::ostream&)) {
    std::ostringstream out;
    write(result, out);
    return std::move(out).str();
}

} // namespace

std::string pathsCsv(const AnalysisResult& result) { return csvText(result, writePathsCsv); }
std::string violationsCsv(const AnalysisResult& result) { return csvText(result, writeViolationsCsv); }
std::string waiversCsv(const AnalysisResult& result) { return csvText(result, writeWaiversCsv); }
std::string outputsCsv(const AnalysisResult& result) { return csvText(result, writeOutputsCsv); }

std::string CsvReport::render(const AnalysisResult& result) const {
    return csvText(result, write);
}

#if defined(__APPLE__)
std::string skippedConnectionsCsv(const AnalysisResult& result) { return csvText(result, writeSkippedConnectionsCsv); }
std::string unknownModuleBoundariesCsv(const AnalysisResult& result) { return csvText(result, writeUnknownModuleBoundariesCsv); }
const std::array<CsvReport, 6> kCsvReports{{
#else
const std::array<CsvReport, 4> kCsvReports{{
#endif
    {"paths.csv", writePathsCsv},
    {"violations.csv", writeViolationsCsv},
    {"waivers.csv", writeWaiversCsv},
    {"outputs.csv", writeOutputsCsv},
#if defined(__APPLE__)
    {"skipped_connections.csv", writeSkippedConnectionsCsv},
    {"unknown_module_boundaries.csv", writeUnknownModuleBoundariesCsv},
#endif
}};

#if defined(__APPLE__)
Result<ReportRecovery> recoverCsvReports(const std::filesystem::path& directory) {
    std::array<std::filesystem::path, std::size(kCsvReports)> files;
    for (std::size_t i = 0; i < files.size(); ++i)
        files[i] = directory / kCsvReports[i].name;
    auto recovery = recoverReportBatch(directory, files);
    if (recovery)
        return recovery;
    // Older macOS builds exported the first four reports. Each attempt validates
    // an exact target list before making changes; arbitrary subsets remain invalid.
    const auto legacy = recoverReportBatch(directory, std::span(files).first(4));
    if (legacy || !legacy.error().message.starts_with("invalid or mismatched CSV publication journal:"))
        return legacy;
    return recovery;
}

std::optional<std::string> writeCsvReports(const AnalysisResult& result, const std::filesystem::path& directory) {
    // Recover the legacy set before the writer locks and validates the current set.
    // A concurrent change remains subject to the writer's own recovery validation.
    if (const auto recovery = recoverCsvReports(directory); !recovery)
        return recovery.error().message;
    std::array<ReportOutput, std::size(kCsvReports)> outputs;
    for (std::size_t i = 0; i < outputs.size(); ++i) {
        const auto& report = kCsvReports[i];
        outputs[i] = {directory / report.name, [write = report.write, &result](std::ostream& out) {
            write(result, out);
        }};
    }
    const auto error = writeReportBatch(directory, outputs);
    if (!error)
        return std::nullopt;
    if (!error->recoveryError.empty())
        return error->recoveryError;
    auto message = "cannot " + std::string(error->failure.action) + " report '" + toUtf8(error->file) + "'";
    if (error->failure.detail)
        message += ": " + error->failure.detail.message();
    for (const auto& restore : error->rollback) {
        message += "\ncannot restore report '" + toUtf8(restore.file) + "': " + restore.detail.message();
        if (!restore.recoveryFile.empty())
            message += "\nprevious report retained at '" + toUtf8(restore.recoveryFile) + "'";
    }
    return message;
}
#endif

} // namespace opencdc::engine
