// Stage 7: HTML and CSV reports.

#include "engine/Acceptance.h"
#include "engine/AnalysisSession.h"
#include "engine/ProjectConfig.h"
#include "engine/Report.h"
#include "engine/ResultJson.h"

#include "../TestUtil.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace opencdc;
using namespace opencdc::engine;

namespace {

std::shared_ptr<const AnalysisResult> run(const char* project) {
    auto cfg = loadProjectFile(test::examplesDir() / "cdc_advanced" / project);
    REQUIRE(cfg);
    NullProgressSink progress;
    CancellationToken cancel;
    return AnalysisSession().run(cfg.value(), progress, cancel);
}

std::size_t count(std::string_view text, std::string_view needle) {
    std::size_t n = 0;
    for (auto pos = text.find(needle); pos != std::string::npos; pos = text.find(needle, pos + 1))
        ++n;
    return n;
}

/// Minimal RFC 4180 reader (quoted fields, doubled quotes, CRLF).
std::vector<std::vector<std::string>> parseCsv(std::string text) {
    if (text.starts_with("\xEF\xBB\xBF"))
        text.erase(0, 3);
    std::vector<std::vector<std::string>> rows(1);
    std::string field;
    bool quoted = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quoted) {
            if (c == '"' && i + 1 < text.size() && text[i + 1] == '"') {
                field += '"';
                ++i;
            }
            else if (c == '"') {
                quoted = false;
            }
            else {
                field += c;
            }
        }
        else if (c == '"') {
            quoted = true;
        }
        else if (c == ',') {
            rows.back().push_back(std::move(field));
            field.clear();
        }
        else if (c == '\r') {
        }
        else if (c == '\n') {
            rows.back().push_back(std::move(field));
            field.clear();
            rows.emplace_back();
        }
        else {
            field += c;
        }
    }
    if (rows.back().empty())
        rows.pop_back();
    return rows;
}

} // namespace

TEST_CASE("HTML explains observed output depth without embedded schematics", "[report][output-observation]") {
    AnalysisResult result;
    auto cdc = std::make_shared<cdc::CdcResult>();
    auto& path = cdc->paths.emplace_back();
    path.id = 0;
    path.syncStages = 3;
    path.syncType = cdc::SyncType::ThreeFlop;
    path.status = cdc::AnalysisStatus::Violation;
    path.outputObservation = 0;
    cdc->outputObservations.push_back({"top.out<&>", {"port<&>.v", 7}, {{"top.s1", 0}, {"top.s2[1]", 1}}});
    cdc->outputObservations.front().connection = cdc::OutputConnection::Logic;
    cdc->outputObservations.front().otherOutputs.push_back(
        {"top.extra<&>", {"extra<&>.v", 13}, cdc::OutputConnection::Inverted});
    cdc->outputObservations.front().outputsOmitted = true;
    result.cdc = cdc;
    result.project.options.minSyncStages = 3;
    HtmlReportOptions options;
    options.schematics = false;
    const auto html = toHtmlReport(result, options);
    CHECK(html.find("<th>Earliest observed output</th>") != std::string::npos);
    CHECK(html.find("top.out&lt;&amp;&gt; · Output via logic") != std::string::npos);
    CHECK(html.find("port&lt;&amp;&gt;.v:7") != std::string::npos);
    CHECK(html.find("top.extra&lt;&amp;&gt; · Inverted output") != std::string::npos);
    CHECK(html.find("extra&lt;&amp;&gt;.v:13") != std::string::npos);
    CHECK(html.find("More output bits omitted.") != std::string::npos);
    CHECK(html.find("2 samples; configured minimum 3; recognized chain 3 stages; below configured minimum") != std::string::npos);
    CHECK(html.find("top.s2[1]") != std::string::npos);
    CHECK(html.find("External interface timing is not verified") != std::string::npos);
    CHECK(html.find("top.out<&>") == std::string::npos);
    CHECK(html.find("<svg") == std::string::npos);
    auto control = *cdc;
    control.paths[0].outputObservation = cdc::kNoOutputObservation;
    result.cdc = std::make_shared<cdc::CdcResult>(std::move(control));
    CHECK(toHtmlReport(result, options).find("<th>Earliest observed output</th>") == std::string::npos);
}

TEST_CASE("Strict HTML report links to the first contributing diagnostic and escapes its notes", "[report]") {
    AnalysisResult result;
    result.diagnostics = {
        {"CON-IGNORED", Severity::Info, "Other diagnostic", {}, {}},
        {"CON-UNMATCHED", Severity::Info, "JTAG clock absent", {"board.sdc", 13},
         {"TCK declaration at board.sdc:12", "<tag> & \"quoted\""}},
        {"FE-TEST", Severity::Warning, "A warning", {"board.v", 4}, {}},
        {"CON-UNMATCHED", Severity::Warning, "Another unmatched target", {"board.sdc", 21}, {}},
    };
    const auto acceptance = evaluateAcceptance(result);
    const std::string html = toHtmlReport(result, {}, &acceptance);
    const auto linked = [&](std::string_view code, const char* anchor) {
        const auto row = html.find("<code>" + std::string(code) + "</code>");
        REQUIRE(row != std::string::npos);
        return std::string_view(html).substr(row, html.find("</tr>", row) - row).find(anchor) != std::string_view::npos;
    };
    CHECK(linked("unmatched-constraints", "href=\"#diag-1\""));
    CHECK(linked("analysis-warnings", "href=\"#diag-2\""));
    CHECK_FALSE(linked("cdc-unavailable", "href="));
    CHECK(html.find("id=\"diag-1\"><td>info</td><td>CON-UNMATCHED</td>") != std::string::npos);
    CHECK(html.find("TCK declaration at board.sdc:12") != std::string::npos);
    CHECK(html.find("&lt;tag&gt; &amp; &quot;quoted&quot;") != std::string::npos);
    CHECK(html.find("<tag>") == std::string::npos);
}

TEST_CASE("Strict HTML report links to rendered paths and unwaived outputs", "[report]") {
    AnalysisResult result;
    auto cdc = std::make_shared<cdc::CdcResult>();
    cdc->paths.resize(3);
    cdc->paths[0].id = 0;
    cdc->paths[0].relation = clock::ClockRelation::Unknown;
    cdc->paths[0].status = cdc::AnalysisStatus::Safe;
    cdc->paths[1].id = 1;
    cdc->paths[1].relation = clock::ClockRelation::Asynchronous;
    cdc->paths[1].status = cdc::AnalysisStatus::Violation;
    cdc->paths[2].id = 2;
    cdc->paths[2].relation = clock::ClockRelation::Asynchronous;
    cdc->paths[2].status = cdc::AnalysisStatus::PotentialRisk;
    cdc->paths[2].unverified.push_back("Protocol timing");
    cdc->stats.unknownRelation = 1;
    cdc->outputs.resize(2);
    cdc->outputs[0].waiver = "W-review";
    cdc->stats.outputCrossings = 1;
    result.cdc = cdc;
    const auto acceptance = evaluateAcceptance(result);
    const auto details = [](const std::string& html, std::string_view code) {
        const auto row = html.find("<code>" + std::string(code) + "</code>");
        REQUIRE(row != std::string::npos);
        return std::string_view(html).substr(row, html.find("</tr>", row) - row);
    };
    HtmlReportOptions opt;
    opt.schematics = false;
    const auto complete = toHtmlReport(result, opt, &acceptance);
    CHECK(details(complete, "unknown-clock-crossings").find("href=\"#p0\"") != std::string_view::npos);
    CHECK(details(complete, "unverified-protocol-paths").find("href=\"#p2\"") != std::string_view::npos);
    CHECK(details(complete, "output-crossings").find("href=\"#output-1\"") != std::string_view::npos);
    CHECK(complete.find("id=\"output-1\"") != std::string::npos);
    opt.maxPaths = 1;
    const auto limited = toHtmlReport(result, opt, &acceptance);
    CHECK(details(limited, "violating-paths").find("href=\"#p1\"") != std::string_view::npos);
    CHECK(details(limited, "unknown-clock-crossings").find("omitted by the report limit") != std::string_view::npos);
    CHECK(details(limited, "unverified-protocol-paths").find("href=") == std::string_view::npos);
}

TEST_CASE("HTML report contains every section, path and schematic", "[report]") {
    auto r = run("cdc_advanced_waived.ocdc.json");
    REQUIRE(r->cdc);
    const std::string html = toHtmlReport(*r);
    CHECK(html.starts_with("<!DOCTYPE html>"));
    CHECK(html.ends_with("</html>\n"));
    for (const char* id : {"summary", "stages", "clocks", "rules", "paths", "structures", "details", "waivers",
                           "diagnostics", "unsupported"})
        CHECK(html.find(std::string("id=\"") + id + "\"") != std::string::npos);
    const auto paths = r->cdc->paths.size();
    CHECK(count(html, "<div class=\"path\" id=\"p") == paths);
    CHECK(count(html, "<svg ") == paths);
    CHECK(count(html, "<svg ") == count(html, "</svg>"));
    CHECK(html.find("Waived by W-CFG") != std::string::npos);
    CHECK(html.find("CDC-010") != std::string::npos); // every rule is listed
    CHECK(html.find("<script") == std::string::npos); // no scripts needed

    HtmlReportOptions noSvg;
    noSvg.schematics = false;
    CHECK(count(toHtmlReport(*r, noSvg), "<svg ") == 0);
    HtmlReportOptions limited;
    limited.maxSchematics = 3;
    const auto small = toHtmlReport(*r, limited);
    CHECK(count(small, "<svg ") == 0);
    CHECK(small.find("Schematics are left out") != std::string::npos);
    CHECK(small.find("id=\"limited\"") == std::string::npos);

    // Path limits retain protocol-only review even without a rule hit.
    std::size_t attention = 0;
    for (const auto& p : r->cdc->paths)
        attention += !p.hits.empty() || p.status != cdc::AnalysisStatus::Safe || p.hasUnverifiedProtocol() ? 1U : 0U;
    REQUIRE(attention < paths);
    REQUIRE(attention > 2);
    HtmlReportOptions few;
    few.maxPaths = paths - 1;
    const auto focused = toHtmlReport(*r, few);
    CHECK(focused.find("id=\"limited\"") != std::string::npos);
    CHECK(count(focused, "<div class=\"path\" id=\"p") == attention);
    CHECK(count(focused, "<svg ") == attention);
    for (const auto& p : r->cdc->paths) {
        const bool listed = focused.find("id=\"p" + std::to_string(p.id) + "\"") != std::string::npos;
        CHECK(listed == (!p.hits.empty() || p.status != cdc::AnalysisStatus::Safe || p.hasUnverifiedProtocol()));
    }
    few.maxPaths = 2;
    const auto capped = toHtmlReport(*r, few);
    CHECK(count(capped, "<div class=\"path\" id=\"p") == 2);
    CHECK(capped.find("only the 2 of " + std::to_string(attention)) != std::string::npos);
}

TEST_CASE("HTML stream preserves relation directions and atomic publication", "[report]") {
    AnalysisResult result;
    auto clocks = std::make_shared<clock::ClockModel>();
    for (const auto* name : {"A<&", "B", "C"})
        clocks->clocks.emplace_back().name = name;
    clocks->initRelations();
    const clock::ClockId a{0}, b{1}, c{2};
    using clock::ClockRelation;
    clocks->setRelation(a, b, ClockRelation::Unknown, "both <unknown>");
    clocks->setDirectionalRelation(a, c, ClockRelation::Synchronous, "known forward");
    clocks->setDirectionalRelation(c, a, ClockRelation::Unknown, "reverse \"only\"");
    clocks->setRelation(b, c, ClockRelation::Asynchronous, "declared groups");
    result.clocks = clocks;
    result.diagnostics = {{"CLK-TEST", Severity::Info, std::string(70 * 1024, 'x') + "<end>", {}, {"tail & note"}}};
    const auto acceptance = evaluateAcceptance(result);
    const auto html = toHtmlReport(result, {}, &acceptance);
    CHECK(html.find("2 clock pair(s) have an unknown relation") != std::string::npos);
    CHECK(html.find("A&lt;&amp; &lt;-&gt; B</td><td>both &lt;unknown&gt;") != std::string::npos);
    CHECK(html.find("C -&gt; A&lt;&amp;</td><td>reverse &quot;only&quot;") != std::string::npos);
    CHECK(html.find("A&lt;&amp; -&gt; C</td>") == std::string::npos);
    CHECK(html.find("&lt;end&gt;<br><span class=\"meta\">tail &amp; note</span>") != std::string::npos);
    CHECK(html.ends_with("</body></html>\n"));

#if defined(__APPLE__)
    test::TempDir directory;
    const auto path = directory.path() / "report.html";
    {
        std::ofstream original(path);
        original << "previous report";
        REQUIRE(original);
    }
    const auto read = [&] {
        std::ifstream input(path, std::ios::binary);
        REQUIRE(input);
        return std::string(std::istreambuf_iterator<char>{input}, {});
    };
    const auto render = [&](std::ostream& out) { writeHtmlReport(result, out, {}, &acceptance); };
    REQUIRE(writeFileAtomically(path, [&](std::ostream& out) {
        render(out);
        out.setstate(std::ios::badbit);
    }, FileWriteMode::ReplaceTarget));
    CHECK(read() == "previous report");
    REQUIRE_FALSE(writeFileAtomically(path, render, FileWriteMode::ReplaceTarget));
    CHECK((read() == html));
#endif
}

TEST_CASE("CSV reports: one row per path / hit, RFC 4180 quoting", "[report]") {
    auto r = run("cdc_advanced_waived.ocdc.json");
    REQUIRE(r->cdc);
    const auto paths = parseCsv(pathsCsv(*r));
    REQUIRE(paths.size() == r->cdc->paths.size() + 1);
    const auto& header = paths.front();
    for (const auto& row : paths)
        CHECK(row.size() == header.size());
    CHECK(header.front() == "id");
    const auto col = [&](std::string_view name) {
        return static_cast<std::size_t>(std::ranges::find(header, name) - header.begin());
    };
    std::size_t waivedRows = 0;
    for (std::size_t i = 1; i < paths.size(); ++i) {
        const auto& p = r->cdc->paths[i - 1];
        CHECK(paths[i][col("id")] == std::to_string(p.id));
        CHECK(paths[i][col("source")] == p.srcName);
        CHECK(paths[i][col("fingerprint")] == p.fingerprint);
        waivedRows += paths[i][col("waived")] == "yes" ? 1U : 0U;
    }
    CHECK(waivedRows == 3); // a_start, a_mode, a_cfg

    std::size_t hits = 0;
    for (const auto& p : r->cdc->paths)
        hits += p.hits.size();
    const auto viol = parseCsv(violationsCsv(*r));
    REQUIRE(viol.size() == hits + 1);
    std::size_t waived = 0;
    bool quotedMessage = false;
    for (std::size_t i = 1; i < viol.size(); ++i) {
        CHECK(viol[i].size() == viol.front().size());
        waived += viol[i][4].empty() ? 0U : 1U;
        quotedMessage = quotedMessage || viol[i][5].find(',') != std::string::npos; // survived quoting
    }
    CHECK(waived == r->waivedHits());
    CHECK(quotedMessage);

#if defined(__APPLE__)
    AnalysisResult quoted;
    auto crossings = std::make_shared<cdc::CdcResult>();
    auto& path = crossings->paths.emplace_back();
    path.srcName = " top.\"quoted, name\"\r\nnext ";
    quoted.cdc = crossings;

    test::TempDir directory;
    REQUIRE_FALSE(writeCsvReports(quoted, directory.path()));
    for (const auto& report : kCsvReports) {
        std::ifstream input(directory.path() / report.name, std::ios::binary);
        REQUIRE(input);
        const std::string content{std::istreambuf_iterator<char>{input}, {}};
        CHECK(content.starts_with("\xEF\xBB\xBF"));
        CHECK(content.ends_with("\r\n"));
        CHECK(content == report.render(quoted));
        if (std::string_view(report.name) == "paths.csv") {
            const auto rows = parseCsv(content);
            REQUIRE(rows.size() == 2);
            CHECK(rows[1][col("source")] == path.srcName);
        }
    }
#endif
}

TEST_CASE("CSV and HTML: waivers with their state, output crossings", "[report][waiver]") {
    auto r = run("cdc_advanced_waived.ocdc.json");
    REQUIRE(r->cdc);
    const auto w = parseCsv(waiversCsv(*r));
    REQUIRE(w.size() == r->cdc->waivers.size() + 1);
    const auto& header = w.front();
    const auto col = [&](std::string_view name) {
        return static_cast<std::size_t>(std::ranges::find(header, name) - header.begin());
    };
    REQUIRE(col("state") < header.size());
    for (std::size_t i = 1; i < w.size(); ++i) {
        const auto& rec = r->cdc->waivers[i - 1];
        CHECK(w[i].size() == header.size());
        CHECK(w[i][col("id")] == rec.id);
        CHECK(w[i][col("state")] == "active");
        CHECK(w[i][col("uses")] == std::to_string(rec.uses));
        CHECK(w[i][col("line")] == std::to_string(rec.loc.line));
    }
    const std::string html = toHtmlReport(*r);
    CHECK(html.find("2 waiver(s): 2 active, 0 expiring") != std::string::npos);
    CHECK(html.find("waivers to review (unused, expiring, expired)") != std::string::npos);

    // a project without output delays has an output CSV with the header only
    CHECK(parseCsv(outputsCsv(*r)).size() == 1);
    auto cfg = loadProjectFile(test::examplesDir() / "output_ports" / "output_ports.ocdc.json");
    REQUIRE(cfg);
    NullProgressSink progress;
    CancellationToken cancel;
    auto o = AnalysisSession().run(cfg.value(), progress, cancel);
    REQUIRE(o->cdc);
    const auto out = parseCsv(outputsCsv(*o));
    REQUIRE(out.size() == 3); // header, sys_flag, dbg_led
    const auto ocol = [&](std::string_view name) {
        return static_cast<std::size_t>(std::ranges::find(out.front(), name) - out.front().begin());
    };
    std::size_t waived = 0;
    for (std::size_t i = 1; i < out.size(); ++i) {
        CHECK(out[i][ocol("driver_clock")] == "clk_sys");
        CHECK(out[i][ocol("output_delay_clock")] == "clk_io");
        waived += out[i][ocol("waiver")] == "W-LED" ? 1U : 0U;
        CHECK(out[i][ocol("fingerprint")].size() == 16);
    }
    CHECK(waived == 1);
}

TEST_CASE("HTML marks unused and expired waivers", "[report][waiver]") {
    test::TempDir dir;
    auto cfg = loadProjectFile(test::examplesDir() / "cdc_advanced" / "cdc_advanced.ocdc.json");
    REQUIRE(cfg);
    cfg.value().waivers = {dir.write("w.json", "{\"format\": \"opencdc-waivers\", \"version\": 1, \"waivers\": ["
                                               "{\"id\": \"W-STALE\", \"source\": \"cdc_advanced.nosuch\", \"reason\": \"r\"},"
                                               "{\"id\": \"W-OLD\", \"rule\": \"CDC-007\", \"reason\": \"r\", "
                                               "\"expires\": \"2020-01-01\"}]}")};
    NullProgressSink progress;
    CancellationToken cancel;
    auto r = AnalysisSession().run(cfg.value(), progress, cancel);
    REQUIRE(r->cdc);
    const std::string html = toHtmlReport(*r);
    CHECK(html.find("2 waiver(s): 0 active, 0 expiring, <span class=\"fail\">1 unused</span>, <span "
                    "class=\"fail\">1 expired</span>") != std::string::npos);
    CHECK(html.find("<td class=\"fail\">unused</td>") != std::string::npos);
    CHECK(html.find("<td class=\"fail\">expired</td>") != std::string::npos);
    const auto w = parseCsv(waiversCsv(*r));
    REQUIRE(w.size() == 3);
    CHECK(w[1][1] == "unused");
    CHECK(w[2][1] == "expired");
}

TEST_CASE("Skipped black-box register connections report capture clocks and edges", "[report][clock]") {
    test::TempDir dir;
    ProjectConfig config;
    config.top = "top";
    config.sources = {dir.write("top.v", R"(
module top(input clk, input enable, output reg q_pos, q_neg, q_latch, q_unknown, output timed);
    wire data_from_ip, floating_clk;
    opaque u_ip(.data_out(data_from_ip));
    always @(posedge clk) q_pos <= data_from_ip;
    always @(negedge clk) q_neg <= data_from_ip;
    always @* if (enable) q_latch <= data_from_ip;
    always @(posedge floating_clk) q_unknown <= data_from_ip;
    assign timed = data_from_ip;
endmodule
)")};
    config.constraints = {dir.write("clocks.sdc", R"(
create_clock -name clk -period 10 [get_ports clk]
create_clock -add -name second -period 13 [get_ports clk]
set_output_delay -clock clk 1 [get_ports timed]
)")};
    NullProgressSink progress;
    CancellationToken cancel;
    const auto result = AnalysisSession().run(config, progress, cancel);
    REQUIRE(result->cdc);
    const auto json = nlohmann::json::parse(toJson(*result));
    const auto& skipped = json.at("cdc").at("skippedConnections");
    const auto& sourceRows = skipped.at("fromUnclockedSources");
    const auto capture = [&](std::string_view name) {
        const auto row = std::ranges::find_if(sourceRows, [&](const auto& entry) {
            return entry.value("destinationRegister", std::string()) == name;
        });
        REQUIRE(row != sourceRows.end());
        REQUIRE(row->at("sourceKind") == "black-box");
        return row->at("captureClocking");
    };
    const auto rising = capture("top.q_pos");
    const auto falling = capture("top.q_neg");
    const auto unknown = capture("top.q_unknown");
    CHECK(rising.at("status") == "resolved");
    CHECK(falling.at("status") == "resolved");
    CHECK(rising.at("clocks") == nlohmann::json::parse(R"([{"clock":"clk","edge":"posedge"},{"clock":"second","edge":"posedge"}])"));
    CHECK(falling.at("clocks") == nlohmann::json::parse(R"([{"clock":"clk","edge":"negedge"},{"clock":"second","edge":"negedge"}])"));
    CHECK(unknown.at("status") == "unresolved");
    CHECK(unknown.at("clocks").empty());
    REQUIRE(std::ranges::any_of(sourceRows, [](const auto& row) { return row.contains("destinationLatch"); }));
    for (const auto& row : sourceRows)
        if (row.contains("destinationLatch"))
            CHECK_FALSE(row.contains("captureClocking"));
    const auto& output = skipped.at("toTimedOutputs").at(0);
    CHECK(output.at("outputClock") == "clk");
    CHECK_FALSE(output.contains("captureClocking"));

#if defined(__APPLE__)
    const auto csv = parseCsv(skippedConnectionsCsv(*result));
    REQUIRE(csv.size() == result->cdc->skippedFromUnclockedSources.size() +
                          result->cdc->skippedToUnclockedDestinations.size() +
                          result->cdc->skippedToTimedOutputs.size() + 1);
    const auto csvRow = [&](std::string_view destination) -> const std::vector<std::string>& {
        const auto found = std::ranges::find_if(csv, [&](const auto& row) { return row[3] == destination; });
        REQUIRE(found != csv.end());
        return *found;
    };
    CHECK(csvRow("top.q_pos")[7].find("clk (rising)") != std::string::npos);
    CHECK(csvRow("top.q_neg")[7].find("second (falling)") != std::string::npos);
    CHECK(csvRow("top.q_latch")[7].empty());
    CHECK(csvRow("top.q_pos")[12].find("top.u_ip (opaque)") != std::string::npos);
    CHECK(csvRow("top.q_pos")[13] == "complete");
    CHECK(csvRow("top.timed")[7] == "clk (rising)");
    CHECK(csvRow("top.timed")[8] == "setup and hold");
    const auto boundaries = parseCsv(unknownModuleBoundariesCsv(*result));
    REQUIRE(boundaries.size() == result->cdc->uncheckedModuleConnections.size() + 1);
#endif
    const auto html = toHtmlReport(*result);
    const auto storageStart = html.find("id=\"skipped-black-box-sources\"");
    REQUIRE(storageStart != std::string::npos);
    const auto storageEnd = html.find("</table>", storageStart);
    REQUIRE(storageEnd != std::string::npos);
    const auto storage = std::string_view(html).substr(storageStart, storageEnd - storageStart);
    REQUIRE(result->clocks);
    const auto clk = result->clocks->find("clk");
    const auto second = result->clocks->find("second");
    REQUIRE(clk);
    REQUIRE(second);
    const auto anchor = [](clock::ClockId id) { return "clock-definition-" + std::to_string(id.index()); };
    const auto link = [&](clock::ClockId id, std::string_view name) {
        return "<a href=\"#" + anchor(id) + "\">" + std::string(name) + "</a>";
    };
    const auto firstLink = link(*clk, "clk");
    const auto secondLink = link(*second, "second");
    CHECK(count(html, "id=\"" + anchor(*clk) + "\"><td>clk</td>") == 1);
    CHECK(count(html, "id=\"" + anchor(*second) + "\"><td>second</td>") == 1);
    CHECK(storage.find("<th>Capture clock</th>") != std::string_view::npos);
    CHECK(storage.find("<td>" + firstLink + " (rising), " + secondLink + " (rising)</td>") != std::string_view::npos);
    CHECK(storage.find("<td>" + firstLink + " (falling), " + secondLink + " (falling)</td>") != std::string_view::npos);
    CHECK(storage.find("<td>unresolved clock</td>") != std::string_view::npos);
    const auto referenceTable = [](const std::string& document) {
        const auto start = document.find("id=\"skipped-black-box-timed-outputs\"");
        REQUIRE(start != std::string::npos);
        const auto end = document.find("</table>", start);
        REQUIRE(end != std::string::npos);
        return std::string_view(document).substr(start, end - start);
    };
    CHECK(referenceTable(html).find("<td>" + firstLink + " (rising)</td>") != std::string_view::npos);
    const auto reviewAnchor = [](clock::ClockId id) { return "black-box-clock-" + std::to_string(id.index()); };
    const auto review = [&](const std::string& document, clock::ClockId id) {
        const auto start = document.find("id=\"" + reviewAnchor(id) + "\"");
        REQUIRE(start != std::string::npos);
        const auto end = document.find("</div>", start);
        REQUIRE(end != std::string::npos);
        return std::string_view(document).substr(start, end - start);
    };
    const auto rowAnchorFor = [&](std::string_view name) {
        const auto label = storage.find("<td>" + std::string(name) + "</td>");
        REQUIRE(label != std::string_view::npos);
        const auto start = storage.rfind("id=\"black-box-storage-", label);
        REQUIRE(start != std::string_view::npos);
        return storage.substr(start + 4, storage.find('"', start + 4) - start - 4);
    };
    CHECK(html.find("<th>Black-box skips</th>") != std::string::npos);
    CHECK(html.find("href=\"#" + reviewAnchor(*clk) + "\">Review 3</a>") != std::string::npos);
    CHECK(html.find("href=\"#" + reviewAnchor(*second) + "\">Review 2</a>") != std::string::npos);
    for (const auto id : {*clk, *second}) {
        const auto links = review(html, id);
        for (const std::string_view name : {"top.q_pos", "top.q_neg"})
            CHECK(links.find("href=\"#" + std::string(rowAnchorFor(name)) + "\">" + std::string(name) + "</a>") !=
                  std::string_view::npos);
        CHECK(links.find("top.q_latch") == std::string_view::npos);
        CHECK(links.find("top.q_unknown") == std::string_view::npos);
    }
    CHECK(review(html, *clk).find(firstLink) != std::string_view::npos);
    CHECK(review(html, *clk).find("href=\"#black-box-output-1\">top.timed</a> (timed output)") != std::string_view::npos);
    CHECK(review(html, *second).find("black-box-output-1") == std::string_view::npos);

    auto ambiguous = *result;
    auto clocks = std::make_shared<clock::ClockModel>(*result->clocks);
    auto duplicate = clocks->clock(*clk);
    duplicate.master = *clk;
    clocks->clocks.push_back(std::move(duplicate));
    clocks->initRelations();
    const auto qPos = std::ranges::find(result->cdc->nodes, "top.q_pos", &cdc::SourceNode::name);
    REQUIRE(qPos != result->cdc->nodes.end());
    clocks->registers.at(qPos->index).clocks.push_back({*clk, ir::Edge::Neg});
    ambiguous.clocks = clocks;
    const auto ambiguousHtml = toHtmlReport(ambiguous);
    const auto refTable = referenceTable(ambiguousHtml);
    CHECK(refTable.find("<td>clk (rising)</td>") != std::string_view::npos);
    CHECK(refTable.find(firstLink) == std::string_view::npos);
    CHECK(review(ambiguousHtml, *clk).find("black-box-output-1") == std::string_view::npos);
    CHECK(count(review(ambiguousHtml, *clk), ">top.q_pos</a>") == 1);
    CHECK(ambiguousHtml.find("href=\"#" + reviewAnchor(*clk) + "\">Review 2</a>") != std::string::npos);
    const auto lastId = clock::ClockId{static_cast<std::uint32_t>(clocks->clocks.size() - 1)};
    CHECK(ambiguousHtml.find(reviewAnchor(lastId)) == std::string::npos);
    const auto derivedStart = ambiguousHtml.find("id=\"" + anchor(lastId) + "\"");
    REQUIRE(derivedStart != std::string::npos);
    const auto derivedEnd = ambiguousHtml.find("</tr>", derivedStart);
    REQUIRE(derivedEnd != std::string::npos);
    CHECK(std::string_view(ambiguousHtml).substr(derivedStart, derivedEnd - derivedStart).find(firstLink) !=
          std::string_view::npos);
}

TEST_CASE("HTML links black-box boundaries to the rendered skipped connections of each instance", "[report]") {
    test::TempDir dir;
    ProjectConfig config;
    config.name = "black-box-index";
    config.top = "top";
    config.sources = {dir.write("top.v", R"(
module top(input clk, output reg q, q_hi, q_expr, q_late, q_wide,
           output reg [1:0] q_pair, q_group, output timed);
    wire [3:0] bus;
    wire [8192:0] wide;
    missing_ip low(.data_out(bus[0]), .wide_out(wide[0]));
    missing_ip \high<&> (.data_out(bus[3]), .wide_out(wide[8192:1]));
    missing_ip overflow(.data_out(bus[1]));
    missing_ip idle(.data_out(bus[2]));
    always @(posedge clk) q <= bus[0];
    always @(posedge clk) q_hi <= bus[3];
    always @(posedge clk) q_expr <= ^{bus[3], bus[0]};
    always @(posedge clk) q_late <= bus[1];
    always @(posedge clk) q_pair <= {bus[3], bus[0]};
    always @(posedge clk) q_group <= {^{bus[3], bus[1], bus[0]}, ^{bus[3], bus[0]}};
    always @(posedge clk) q_wide <= ^wide;
    assign timed = bus[3];
endmodule
)")};
    config.constraints = {dir.write("clock.sdc", R"(
create_clock -name clk -period 10 [get_ports clk]
set_output_delay -clock clk 1 [get_ports timed]
)")};
    NullProgressSink progress;
    CancellationToken cancel;
    const auto result = AnalysisSession().run(config, progress, cancel);
    REQUIRE(result->cdc);
    REQUIRE(result->view);
    const auto& boundaries = result->cdc->uncheckedModuleConnections;
    const auto anchor = [&](std::string_view instance) {
        const auto boundary = std::ranges::find(boundaries, instance, &cdc::UncheckedModuleConnection::instance);
        REQUIRE(boundary != boundaries.end());
        const auto driver = boundary->driver;
        return "black-box-instance-" + std::to_string(driver.parent.value) + "-" + std::to_string(driver.child);
    };
    const auto low = anchor("top.low");
    const auto high = anchor("top.\\high<&> ");
    const auto overflow = anchor("top.overflow");
    const auto idle = anchor("top.idle");
    const auto section = [](const std::string& html, const std::string& id, std::string_view closingTag) {
        const auto start = html.find("id=\"" + id + "\"");
        REQUIRE(start != std::string::npos);
        const auto end = html.find(closingTag, start);
        REQUIRE(end != std::string::npos);
        return std::string_view(html).substr(start, end - start);
    };

    SECTION("Module counts include instances beyond the port preview and instances with no signal") {
        auto extended = *result;
        auto cdc = std::make_shared<cdc::CdcResult>(*result->cdc);
        extended.cdc = cdc;
        auto& rows = cdc->uncheckedModuleConnections;
        const auto port = rows.front();
        for (int i = 0; i < 500; ++i) {
            auto extra = port;
            extra.port = "extra_" + std::to_string(i);
            rows.push_back(std::move(extra));
        }
        rows.push_back({"top.unwired", "opaque<&>", {}, {}, {}, {ir::InstanceId{0}, 1000}});
        const auto html = toHtmlReport(extended);
        const auto boundary = section(html, "unknown-module-boundaries", "</table>");
        CHECK(boundary.find("Unknown module types: 2 &middot; Instances: 5 &middot; Ports connected to design signals: 506")
              != std::string_view::npos);
        CHECK(boundary.find("<li>missing_ip (4)</li>") != std::string_view::npos);
        CHECK(boundary.find("<li>opaque&lt;&amp;&gt; (1)</li>") != std::string_view::npos);
        CHECK(boundary.find("Showing 500 of 507 rows") != std::string_view::npos);
    }

    SECTION("Sparse reads identify actual drivers, including differing reads with the same hull") {
        const auto html = toHtmlReport(*result);
        const auto boundary = section(html, "unknown-module-boundaries", "</table>");
        CHECK(boundary.find("href=\"#" + low + "\">Review 4</a>") != std::string_view::npos);
        CHECK(boundary.find("href=\"#" + high + "\">Review 5</a>") != std::string_view::npos);
        CHECK(boundary.find("href=\"#" + idle + "\"") == std::string_view::npos);
        CHECK(html.find("id=\"" + idle + "\"") == std::string::npos);
        const auto lowLinks = section(html, low, "</details>");
        const auto highLinks = section(html, high, "</details>");
        const auto shared = lowLinks.find(">top.q_pair</a>");
        REQUIRE(shared != std::string_view::npos);
        const auto sharedStart = lowLinks.rfind("href=\"#", shared);
        REQUIRE(sharedStart != std::string_view::npos);
        CHECK(highLinks.find(lowLinks.substr(sharedStart, shared - sharedStart)) != std::string_view::npos);
        CHECK(highLinks.find("top.\\high&lt;&amp;&gt;  (missing_ip)") != std::string_view::npos);
        CHECK(highLinks.find("href=\"#black-box-output-1\">top.timed</a> (timed output)") != std::string_view::npos);
        const auto timedRow = section(html, "black-box-output-1", "</tr>");
        CHECK(timedRow.find("href=\"#" + high + "\"") != std::string_view::npos);
        CHECK(timedRow.find("setup and hold") != std::string_view::npos);
        CHECK(lowLinks.find(">top.q_expr</a>") != std::string_view::npos);
        CHECK(highLinks.find(">top.q_expr</a>") != std::string_view::npos);
        const auto middleLinks = section(html, overflow, "</details>");
        CHECK(middleLinks.find(">top.q_expr</a>") == std::string_view::npos);
        CHECK(middleLinks.find(">top.q_group</a>") != std::string_view::npos);
        CHECK(lowLinks.find(">top.q_wide</a>") == std::string_view::npos);
        CHECK(highLinks.find(">top.q_wide</a>") == std::string_view::npos);
        const auto blackBoxTable = section(html, "skipped-black-box-sources", "</table>");
        CHECK(blackBoxTable.find("top.q_wide") != std::string_view::npos);
        CHECK(blackBoxTable.find("Driver could not be determined") != std::string_view::npos);
    }

    SECTION("Rows outside the HTML cap count towards coverage without creating dangling anchors") {
        auto limited = *result;
        auto cdc = std::make_shared<cdc::CdcResult>(*result->cdc);
        limited.cdc = cdc;
        const auto& sources = result->cdc->skippedFromUnclockedSources;
        const auto rowFor = [&](std::string_view destination) {
            const auto row = std::ranges::find_if(sources, [&](const auto& row) {
                return result->cdc->nodes.at(row.destination).name == destination;
            });
            REQUIRE(row != sources.end());
            return *row;
        };
        cdc->skippedFromUnclockedSources.assign(500, rowFor("top.q"));
        cdc->skippedFromUnclockedSources.push_back(rowFor("top.q_hi"));
        cdc->skippedFromUnclockedSources.push_back(rowFor("top.q_late"));
        cdc->skippedFromUnclockedSources.push_back(rowFor("top.q_wide"));
        REQUIRE(result->clocks);
        const auto primary = result->clocks->find("clk");
        REQUIRE(primary);
        auto clocks = std::make_shared<clock::ClockModel>(*result->clocks);
        auto lateClock = clocks->clock(*primary);
        lateClock.name = "outside_preview";
        const auto lateId = clock::ClockId{static_cast<std::uint32_t>(clocks->clocks.size())};
        clocks->clocks.push_back(std::move(lateClock));
        clocks->initRelations();
        const auto& lateDestination = cdc->nodes.at(rowFor("top.q_hi").destination);
        clocks->registers.at(lateDestination.index).clocks = {{lateId, ir::Edge::Pos}};
        limited.clocks = clocks;
        const auto html = toHtmlReport(limited);
        const auto boundary = section(html, "unknown-module-boundaries", "</table>");
        CHECK(boundary.find("href=\"#" + high + "\">Review 1 of 2</a>") != std::string_view::npos);
        CHECK(boundary.find("1 outside the HTML preview") != std::string_view::npos);
        CHECK(html.find("href=\"#" + overflow + "\"") == std::string::npos);
        CHECK(html.find("id=\"" + overflow + "\"") == std::string::npos);
        CHECK(html.find("id=\"black-box-storage-500\"") != std::string::npos);
        CHECK(html.find("black-box-storage-501") == std::string::npos);
        CHECK(html.find("black-box-storage-502") == std::string::npos);
        CHECK(html.find("black-box-storage-503") == std::string::npos);
        CHECK(section(html, "clock-definition-" + std::to_string(primary->index()), "</tr>").find(
                  ">Review 501 of 503</a>") != std::string_view::npos);
        CHECK(section(html, "clock-definition-" + std::to_string(lateId.index()), "</tr>").find(
                  "1 outside the HTML preview") != std::string_view::npos);
        CHECK(html.find("black-box-clock-" + std::to_string(lateId.index())) == std::string::npos);
        CHECK(html.find("1 of 504 skipped black-box connections have incomplete driver evidence") != std::string::npos);
        CHECK(section(html, "black-box-incomplete-evidence", "<h2").find(
                  "Showing 0 of 1 connections with incomplete evidence") != std::string_view::npos);
        CHECK(section(html, high, "</details>").find(">top.timed</a>") != std::string_view::npos);
    }
}

TEST_CASE("Clock reports identify direct black-box output sources for inferred and declared clocks", "[report][clock]") {
    test::TempDir dir;
    ProjectConfig config;
    config.name = "opaque-clock-sources";
    config.top = "top";
    const auto source = dir.write("top.v", R"(
module top(input clk, input d, output reg q, qa, qb, normal_q);
    wire free_clk, declared_a, declared_b;
    wire alias_a = declared_a;
    missing_osc u_free(.clk_out(free_clk));
    missing_osc u_a(.clk_out(declared_a));
    missing_osc u_b(.clk_out(declared_b));
    always @(posedge free_clk) q <= d;
    always @(posedge alias_a) qa <= d;
    always @(negedge declared_b) qb <= d;
    always @(posedge clk) normal_q <= d;
endmodule
)");
    config.sources = {source};
    config.constraints = {dir.write("clocks.sdc", R"(
create_clock -name specified -period 12 [get_nets {declared_a alias_a declared_b}]
)")};
    NullProgressSink progress;
    CancellationToken cancel;
    const auto result = AnalysisSession().run(config, progress, cancel);
    REQUIRE_FALSE(result->hasErrors());
    REQUIRE(result->clocks);
    const auto get = [&](std::string_view name) -> const clock::Clock& {
        const auto found = result->clocks->find(name);
        REQUIRE(found);
        return result->clocks->clock(*found);
    };
    const auto& inferred = get("top.free_clk");
    CHECK(inferred.kind == clock::ClockKind::BlackBox);
    CHECK_FALSE(inferred.periodNs);
    CHECK(inferred.registers() == 1);
    REQUIRE(inferred.blackBoxSources.size() == 1);
    CHECK(inferred.blackBoxSources.front().instance == "top.u_free");
    CHECK(inferred.blackBoxSources.front().location.line == 5);
    const auto& specified = get("specified");
    CHECK(specified.kind == clock::ClockKind::Constraint);
    CHECK(specified.periodNs == 12);
    CHECK(specified.posedgeRegisters == 1);
    CHECK(specified.negedgeRegisters == 1);
    REQUIRE(specified.blackBoxSources.size() == 2);
    CHECK(get("clk").blackBoxSources.empty());
    const auto document = nlohmann::json::parse(toJson(*result));
    const auto& clocks = document.at("clockAnalysis").at("clocks");
    const auto clockRecord = [&](std::string_view name) -> const nlohmann::json& {
        const auto found = std::ranges::find_if(clocks, [&](const auto& record) { return record.at("name") == name; });
        REQUIRE(found != clocks.end());
        return *found;
    };
    const auto& origin = clockRecord("top.free_clk").at("blackBoxSources").at(0);
    CHECK(origin.at("signal") == "top.free_clk");
    CHECK(origin.at("instance") == "top.u_free");
    CHECK(origin.at("module") == "missing_osc");
    CHECK(origin.at("location").at("line") == 5);
    CHECK(clockRecord("specified").at("blackBoxSources").size() == 2);
    CHECK_FALSE(clockRecord("clk").contains("blackBoxSources"));
    const auto html = toHtmlReport(*result);
    CHECK(count(html, "Black-box source: top.u_a (missing_osc)") == 1);
    CHECK(count(html, "Black-box source: top.u_b (missing_osc)") == 1);
    CHECK(count(html, "Black-box source: top.u_free (missing_osc)") == 1);
}

TEST_CASE("Shared black-box connections do not prove a driving instance", "[report][clock]") {
    test::TempDir dir;
    ProjectConfig config;
    config.top = "top";
    config.constraints = {dir.write("clocks.sdc", R"(
create_clock -name clk -period 10 [get_ports clk]
create_clock -name constrained -period 12 [get_nets {specified_clk specified_alias sole_clk}]
set_output_delay -clock clk 1 [get_ports timed]
)")};
    const std::string first =
        "missing_ip first(.data(bus), .duplicate(bus[0]), .c(shared_clk), .s(specified_clk), .sole(sole_clk));\n";
    const std::string second =
        "missing_ip second(.tap(bus[2:1]), .c(shared_clk), .s(specified_clk), .known(clk));\n";
    for (const bool reverse : {false, true}) {
        CAPTURE(reverse);
        config.sources = {dir.write(reverse ? "reversed.v" : "forward.v", R"(
module top(input clk, input d, output reg low, high, disputed, inferred_q, constrained_q,
           output reg [4:0] whole, output timed);
    wire [4:0] bus;
    wire shared_clk, specified_clk, sole_clk;
    wire specified_alias = specified_clk;
    wire [4:0] alias_bus = bus;
)" + (reverse ? second + first : first + second) + R"(
    always @(posedge clk) begin
        low <= alias_bus[0];
        high <= alias_bus[4];
        disputed <= alias_bus[1];
        whole <= alias_bus;
    end
    always @(posedge shared_clk) inferred_q <= d;
    always @(posedge specified_clk) constrained_q <= d;
    assign timed = alias_bus[2];
endmodule
)")};
        NullProgressSink progress;
        CancellationToken cancel;
        const auto result = AnalysisSession().run(config, progress, cancel);
        REQUIRE_FALSE(result->hasErrors());
        REQUIRE(result->clocks);
        REQUIRE(result->cdc);
        const auto& cdc = *result->cdc;
        const auto evidenceFor = [&](std::string_view name) -> const cdc::BlackBoxDriverEvidence& {
            const auto row = std::ranges::find_if(cdc.skippedFromUnclockedSources, [&](const auto& row) {
                return cdc.nodes.at(row.destination).name == name && cdc.nodes.at(row.source).kind == cdc::SourceKind::BlackBox;
            });
            REQUIRE(row != cdc.skippedFromUnclockedSources.end());
            REQUIRE(row->blackBoxDrivers);
            return *row->blackBoxDrivers;
        };
        for (const auto name : {"top.low", "top.high", "top.whole"}) {
            const auto& evidence = evidenceFor(name);
            REQUIRE(evidence.drivers.size() == 1);
            CHECK(cdc::blackBoxDriverInfo(*result->view, evidence.drivers.front()).instance == "top.first");
            CHECK(evidence.complete == (name != std::string_view("top.whole")));
        }
        const auto& disputed = evidenceFor("top.disputed");
        CHECK_FALSE(disputed.complete);
        CHECK(disputed.drivers.empty());
        REQUIRE(cdc.skippedToTimedOutputs.size() == 1);
        const auto& timed = cdc.skippedToTimedOutputs.front();
        REQUIRE(timed.blackBoxDrivers);
        CHECK(timed.blackBoxDrivers->drivers.empty());
        CHECK_FALSE(timed.blackBoxDrivers->complete);
        const auto inferred = result->clocks->find("top.shared_clk");
        const auto constrained = result->clocks->find("constrained");
        REQUIRE(inferred);
        REQUIRE(constrained);
        const auto& inferredClock = result->clocks->clock(*inferred);
        const auto& constrainedClock = result->clocks->clock(*constrained);
        CHECK(inferredClock.registers() == 1);
        CHECK(inferredClock.blackBoxSources.empty());
        CHECK(constrainedClock.registers() == 1);
        CHECK(constrainedClock.periodNs == 12);
        REQUIRE(constrainedClock.blackBoxSources.size() == 1);
        CHECK(constrainedClock.blackBoxSources.front().signalName == "top.sole_clk");
        const auto jsonReport = nlohmann::json::parse(toJson(*result));
        const auto& clockRows = jsonReport.at("clockAnalysis").at("clocks");
        const auto checkAmbiguousSource = [&](clock::ClockId id, std::string_view signal) {
            const auto& record = clockRows.at(id.index()).at("ambiguousBlackBoxSources");
            REQUIRE(record.size() == 1);
            CHECK(record.at(0).at("signal") == signal);
            CHECK(record.at(0).at("location").at("line") == 5);
            CHECK_FALSE(record.at(0).contains("instance"));
        };
        checkAmbiguousSource(*inferred, "top.shared_clk");
        checkAmbiguousSource(*constrained, "top.specified_clk");
        CHECK_FALSE(clockRows.at(0).contains("ambiguousBlackBoxSources"));
        CHECK(std::ranges::count(result->diagnostics, "CLK-BLACKBOX-AMBIGUOUS-DRIVER", &Diagnostic::code) == 2);
        const auto html = toHtmlReport(*result);
        CHECK(count(html, "Driver could not be determined") == 2);
        CHECK(count(html, "Black-box driver unconfirmed</strong> &middot; ") == 2);
        CHECK(html.find("href=\"#black-box-incomplete-evidence\">3 of 5 skipped black-box connections") != std::string::npos);
        const auto indexStart = html.find("id=\"black-box-incomplete-evidence\"");
        REQUIRE(indexStart != std::string::npos);
        const auto indexEnd = html.find("</ul>", indexStart);
        REQUIRE(indexEnd != std::string::npos);
        const auto incomplete = std::string_view(html).substr(indexStart, indexEnd - indexStart);
        CHECK(incomplete.find(">top.whole</a>") != std::string_view::npos);
        CHECK(incomplete.find(">top.disputed</a>") != std::string_view::npos);
        CHECK(incomplete.find("href=\"#black-box-output-1\">top.timed</a>") != std::string_view::npos);
        CHECK(incomplete.find(">top.low</a>") == std::string_view::npos);
        CHECK(incomplete.find(">top.high</a>") == std::string_view::npos);
        CHECK(html.find("id=\"black-box-output-1\"") != std::string::npos);

    }
}

#if defined(__APPLE__)
TEST_CASE("Coverage CSV exports all skipped categories and unknown boundaries without truncation", "[report][csv]") {
    AnalysisResult result;
    auto cdc = std::make_shared<cdc::CdcResult>();
    cdc::SourceNode source, destination;
    source.kind = cdc::SourceKind::BlackBox;
    source.name = "top.桥,\"source\"\nnext";
    source.loc = {"source,\"file\".v", 12, 3};
    destination.name = "top.q";
    destination.loc = {"dest.v", 20, 1};
    cdc->nodes = {source, destination};
    cdc->skippedFromUnclockedSources.push_back({0, 1, cdc::Pin::Data, cdc::MissingClock::Source});
    cdc->skippedToUnclockedDestinations.push_back({1, 0, cdc::Pin::Enable, cdc::MissingClock::Destination});
    cdc->skippedToTimedOutputs.push_back({0, "top.out", {"ports.v", 7, 1}, "out_clk", ir::Edge::Neg,
                                         {"timing.sdc", 9, 1}, false, true});
    cdc->skippedFromUnclockedSources.front().blackBoxDrivers = cdc::BlackBoxDriverEvidence{{{ir::InstanceId{2}, 3}}, true};
    for (unsigned i = 0; i < 601; ++i)
        cdc->uncheckedModuleConnections.push_back({"top.u_" + std::to_string(i), "opaque,桥", "data", "bus[2]",
            {"module.v", i + 1, 1}, {ir::InstanceId{0}, i}});
    cdc->uncheckedModuleConnections.back().port.clear();
    cdc->uncheckedModuleConnections.back().signal.clear();
    result.cdc = cdc;
    const auto rows = parseCsv(skippedConnectionsCsv(result));
    REQUIRE(rows.size() == 4);
    for (const auto& row : rows)
        REQUIRE(row.size() == 15);
    CHECK(rows[1][0] == "unclocked source");
    CHECK(rows[1][1] == source.name);
    CHECK(rows[1][6] == "source");
    CHECK(rows[1][9] == toString(source.loc));
    CHECK(rows[1][12] == "parent=2, child=3");
    CHECK(rows[1][13] == "complete");
    CHECK(rows[2][0] == "unclocked destination");
    CHECK(rows[2][5] == "enable");
    CHECK(rows[2][13] == "not applicable");
    CHECK(rows[3][0] == "timed output");
    CHECK(rows[3][7] == "out_clk (falling)");
    CHECK(rows[3][8] == "hold");
    CHECK(rows[3][11] == "timing.sdc:9:1");
    CHECK(rows[3][13] == "incomplete");
    for (std::size_t i = 1; i < rows.size(); ++i)
        CHECK(rows[i][14].starts_with("Not checked:"));
    const auto boundaries = parseCsv(unknownModuleBoundariesCsv(result));
    REQUIRE(boundaries.size() == 602);
    for (const auto& row : boundaries)
        REQUIRE(row.size() == 6);
    CHECK(boundaries[1][1] == "opaque,桥");
    CHECK(boundaries.back()[0] == "top.u_600");
    CHECK(boundaries.back()[2].empty());
    CHECK(boundaries.back()[3].empty());
    CHECK(boundaries.back()[5].find("were not checked") != std::string::npos);
    AnalysisResult empty;
    CHECK(parseCsv(skippedConnectionsCsv(empty)).size() == 1);
    CHECK(parseCsv(unknownModuleBoundariesCsv(empty)).size() == 1);
}
#endif

#if defined(__APPLE__)
TEST_CASE("Skipped register sources retain known destination capture clocks in reports", "[report][clock]") {
    test::TempDir dir;
    ProjectConfig config;
    config.top = "top";
    config.sources = {dir.write("top.v", R"(
module top(input clk, input d, output reg stage, q_pos, q_neg, held);
    wire missing_clk;
    always @(posedge missing_clk) stage <= d;
    always @(posedge clk) q_pos <= stage;
    always @(negedge clk) q_neg <= stage;
    always @* if (d) held <= stage;
endmodule
)")};
    config.constraints = {dir.write("clocks.sdc", "create_clock -name capture -period 10 [get_ports clk]\n")};
    NullProgressSink progress;
    CancellationToken cancel;
    const auto result = AnalysisSession().run(config, progress, cancel);
    REQUIRE(result->cdc);
    CHECK(result->cdc->paths.empty());
    const auto csv = parseCsv(skippedConnectionsCsv(*result));
    const auto row = [&](std::string_view destination) -> const std::vector<std::string>& {
        const auto found = std::ranges::find_if(csv, [&](const auto& entry) { return entry[3] == destination; });
        REQUIRE(found != csv.end());
        return *found;
    };
    CHECK(row("top.q_pos")[1] == "top.stage");
    CHECK(row("top.q_pos")[6] == "source");
    CHECK(row("top.q_pos")[7] == "capture (rising)");
    CHECK(row("top.q_neg")[7] == "capture (falling)");
    CHECK(row("top.stage")[7] == "unresolved clock");
    CHECK(row("top.held")[7].empty());
    CHECK(row("top.q_pos")[14].find("Source clock domain unavailable for top.stage") != std::string::npos);
    CHECK(row("top.q_pos")[14].find("clock net 'top.missing_clk' is undriven") != std::string::npos);
    CHECK(row("top.stage")[14].find("Source clock domain unavailable for top.d") != std::string::npos);
    CHECK(row("top.stage")[14].find("Destination clock domain unavailable for top.stage") != std::string::npos);
    auto changed = *result;
    auto clockCopy = std::make_shared<clock::ClockModel>(*result->clocks);
    const auto stage = std::ranges::find_if(result->cdc->nodes, [](const auto& node) { return node.name == "top.stage"; });
    REQUIRE(stage != result->cdc->nodes.end());
    clockCopy->registers[stage->index].reason = "undriven, \"时钟\"\n<missing_clk>";
    changed.clocks = clockCopy;
    const auto escaped = parseCsv(skippedConnectionsCsv(changed));
    CHECK(escaped[1][14].find("undriven, \"时钟\"\n<missing_clk>") != std::string::npos);
    CHECK(cdc::skippedClockReason(nullptr, *stage, nullptr, cdc::MissingClock::Source) ==
          "Source clock domain unavailable for top.stage");
    const auto json = nlohmann::json::parse(toJson(*result));
    const auto& sources = json.at("cdc").at("skippedConnections").at("fromUnclockedSources");
    for (const auto& entry : sources) {
        const auto name = entry.value("destinationRegister", std::string());
        if (name == "top.q_pos" || name == "top.q_neg") {
            REQUIRE(entry.contains("captureClocking"));
            CHECK(entry.at("captureClocking").at("status") == "resolved");
            const auto& clocks = entry.at("captureClocking").at("clocks");
            REQUIRE(clocks.size() == 1);
            CHECK(clocks.at(0).at("clock") == "capture");
            CHECK(clocks.at(0).at("edge") == (name == "top.q_pos" ? "posedge" : "negedge"));
        }
        if (entry.contains("destinationLatch"))
            CHECK_FALSE(entry.contains("captureClocking"));
    }
    const auto html = toHtmlReport(*result);
    CHECK(html.find("capture</a> (rising)") != std::string::npos);
    CHECK(html.find("capture</a> (falling)") != std::string::npos);
    CHECK_FALSE(evaluateAcceptance(*result).passed());
}
#endif

TEST_CASE("Human reports explain unchecked scope without a clear-rule safety badge", "[report][review-scope]") {
    for (bool reset : {false, true}) {
        for (bool single : {false, true}) {
            CAPTURE(reset, single);
            AnalysisResult result;
            auto cdc = std::make_shared<cdc::CdcResult>();
            cdc->nodes.resize(1); // JSON paths refer to an existing source node.
            auto& path = cdc->paths.emplace_back();
            path.id = 0;
            path.syncStages = 64;
            path.syncType = reset ? cdc::SyncType::ResetSync : cdc::SyncType::MultiFlop;
            path.syncStatus = cdc::SyncStatus::ProtocolUnverified;
            path.singleStageReviewRequired = single;
            path.unverified = {"Additional coherence condition <pending>"};
            const cdc::ChainRecognitionLimit limit{64, "top.checked<&>", "top.unchecked<&>"};
            if (reset)
                cdc->resetRecognitionLimits.emplace(0, limit);
            else
                cdc->dataRecognitionLimits.emplace(0, limit);
            result.cdc = cdc;
            const auto before = toJson(result);
            const auto reasons = pathReviewReasons(*cdc, path);
            REQUIRE(reasons.size() == (single ? 2 : 1));
            CHECK(reasons[0].find(reset ? "64 reset stages" : "64 data stages") != std::string::npos);
            CHECK(reasons[0].find("Last checked stage: 'top.checked<&>'") != std::string::npos);
            CHECK(reasons[0].find("First unchecked stage: 'top.unchecked<&>'") != std::string::npos);
            if (single)
                CHECK(reasons[1] == cdc::kSingleStageReviewReason);
            HtmlReportOptions options;
            options.schematics = false;
            const auto html = toHtmlReport(result, options);
            CHECK(html.find("<th>Review reasons</th>") != std::string::npos);
            CHECK(html.find("<th>Rule checks</th>") != std::string::npos);
            CHECK(html.find("No unwaived rule violations") != std::string::npos);
            CHECK(html.find("<th>Rule status</th>") == std::string::npos);
            CHECK(html.find("top.unchecked&lt;&amp;&gt;") != std::string::npos);
            CHECK(html.find("top.unchecked<&>") == std::string::npos);
            CHECK(html.find("Additional coherence condition &lt;pending&gt;") != std::string::npos);
            CHECK(html.find("<svg") == std::string::npos);
            CHECK(toJson(result) == before);
            cdc->resetRecognitionLimits.clear();
            cdc->dataRecognitionLimits.clear();
            path.singleStageReviewRequired = false;
            const auto generic = pathReviewReasons(*cdc, path);
            REQUIRE(generic.size() == 1);
            CHECK(generic[0].starts_with("Protocol conditions remain unverified"));
            path.unverified.clear();
            path.syncStatus = cdc::SyncStatus::NecessaryConditionsVerified;
            path.notes.push_back("data chain recognition reached its 64-stage limit; arbitrary note");
            CHECK(pathReviewReasons(*cdc, path).empty());
            CHECK(toHtmlReport(result, options).find("<th>Review reasons</th>") == std::string::npos);
        }
    }
}

TEST_CASE("Review summaries retain failing and waived rule findings", "[report][review-scope]") {
    for (auto status : {cdc::AnalysisStatus::Safe, cdc::AnalysisStatus::NeedsReview,
                        cdc::AnalysisStatus::PotentialRisk, cdc::AnalysisStatus::Violation}) {
        for (bool waived : {false, true}) {
            CAPTURE(status, waived);
            cdc::CdcPath path;
            path.status = status;
            path.waived = waived;
            path.syncStatus = cdc::SyncStatus::ProtocolUnverified;
            const auto summary = ruleCheckSummary(path);
            CHECK((summary.find("No unwaived rule violations") != std::string::npos) == (status == cdc::AnalysisStatus::Safe));
            CHECK((summary.find("Waived rule hits remain listed") != std::string::npos) == waived);
            if (status == cdc::AnalysisStatus::Violation)
                CHECK(summary.find("include a violation") != std::string::npos);
            if (status == cdc::AnalysisStatus::PotentialRisk)
                CHECK(summary.find("include potential risk") != std::string::npos);
            CHECK(path.reviewStatus() == (status == cdc::AnalysisStatus::Safe ? cdc::AnalysisStatus::NeedsReview : status));
        }
    }
}
