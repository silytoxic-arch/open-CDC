// Stage 7: waivers (matching, application, file format, session integration).

#include "core/Progress.h"
#include "core/PathUtil.h"
#include "engine/AnalysisSession.h"
#include "engine/ProjectConfig.h"
#include "engine/Report.h"
#include "engine/ResultJson.h"
#include "engine/WaiverFile.h"
#include "rules/Waiver.h"

#include "../TestUtil.h"
#include "../cdc/CdcTestUtil.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <ctime>
#include <fstream>
#include <iterator>

using namespace opencdc;
using namespace opencdc::cdc;
using opencdc::rules::applyWaivers;
using opencdc::rules::globMatch;

namespace {

WaiverRecord waiver(std::string id, std::string rule, std::string source = {}, std::string expires = {}) {
    WaiverRecord w;
    w.id = std::move(id);
    w.rule = std::move(rule);
    w.source = std::move(source);
    w.reason = "test";
    w.expires = std::move(expires);
    return w;
}

constexpr const char* kTwoBugs = "module top(input clk_a, input clk_b, input d, input e, output reg y, output reg z);\n"
                                 "  reg a, c;\n"
                                 "  always @(posedge clk_a) begin a <= d; c <= e; end\n"
                                 "  always @(posedge clk_b) begin y <= a & e; z <= c & e; end\n"
                                 "endmodule\n";

std::filesystem::path writeFile(const std::string& name, const std::string& text) {
    const auto p = std::filesystem::temp_directory_path() / name;
    std::ofstream(p, std::ios::binary) << text;
    return p;
}

std::size_t countCode(const std::vector<Diagnostic>& d, std::string_view code) {
    return static_cast<std::size_t>(std::ranges::count(d, std::string(code), &Diagnostic::code));
}

} // namespace

TEST_CASE("Glob matching", "[waiver]") {
    CHECK(globMatch("*", ""));
    CHECK(globMatch("*", "top.u.a"));
    CHECK(globMatch("top.*", "top.u.a"));
    CHECK(globMatch("top.u?.a", "top.u1.a"));
    CHECK_FALSE(globMatch("top.u?.a", "top.u12.a"));
    CHECK(globMatch("CDC-00*", "CDC-007"));
    CHECK_FALSE(globMatch("CDC-00*", "CDC-010"));
    CHECK(globMatch("*a*b*", "xxaxxbxx"));
    CHECK_FALSE(globMatch("*a*b", "xxaxxbxx"));
    CHECK(globMatch("top.g[0].*", "top.g[0].s1")); // brackets are literal
    CHECK_FALSE(globMatch("top.a", "top.ab"));
}

TEST_CASE("A joint timing exception waiver covers both clauses", "[waiver][engine]") {
    CdcPath path;
    const std::string setup = "set_false_path -setup (/project/proof and setup.sdc:2)";
    const std::string hold = "set_false_path -hold (/project/proof_hold.sdc:3)";
    path.timingException = setup + " and " + hold;
    path.timingExceptionSplit = setup.size();
    RuleHit hit;
    hit.ruleId = "CDC-004";

    auto selector = waiver("W-proof", hit.ruleId);
    selector.timingException = "*proof and setup.sdc*";
    CHECK_FALSE(rules::covers(selector, path, hit, {}));
    selector.timingException = "*proof_hold.sdc*";
    CHECK_FALSE(rules::covers(selector, path, hit, {}));
    selector.timingException = "*proof*.sdc*";
    CHECK(rules::covers(selector, path, hit, {}));
    selector.timingException = path.timingException;
    CHECK(rules::covers(selector, path, hit, {}));

    const auto proposal = engine::waiverForException(path, hit);
    CHECK(proposal.timingException ==
          "set_false_path -setup (*proof and setup.sdc:2) and set_false_path -hold (*proof_hold.sdc:3)");
    CHECK(rules::covers(proposal, path, hit, {}));
    CHECK(engine::shortException(path) == "set_false_path -setup proof and setup.sdc:2 and set_false_path -hold proof_hold.sdc:3");
    path.timingException.replace(path.timingException.find("proof_hold.sdc"), std::string("proof_hold.sdc").size(),
                                 "revised_hold.sdc");
    CHECK_FALSE(rules::covers(proposal, path, hit, {}));
}

TEST_CASE("Waivers cover hits, recompute status, and report expired/unused", "[waiver]") {
    auto r = test::cdc::analyze(kTwoBugs);
    REQUIRE(r.cdc->paths.size() == 2);
    const auto& pa = r.path("top.a", "top.y");
    REQUIRE(test::cdc::hasHit(pa, "CDC-001"));
    REQUIRE(pa.status == AnalysisStatus::Violation);

    CollectingDiagnosticSink sink;
    std::vector<WaiverRecord> ws{waiver("W-A", "CDC-001", "top.a"),          // covers a -> y
                                 waiver("W-OLD", "CDC-001", "top.c", "2020-01-01"), // expired
                                 waiver("W-NONE", "CDC-009")};                // unused
    applyWaivers(ws, *r.cdc, "2026-10-21", sink);
    const auto diags = sink.take();
    CHECK(countCode(diags, "WAIVER-EXPIRED") == 1);
    CHECK(countCode(diags, "WAIVER-UNUSED") == 1);

    const auto& a = r.path("top.a", "top.y");
    CHECK(a.hits.front().waiver == "W-A");
    CHECK(a.waived);
    CHECK(a.status == AnalysisStatus::Safe);
    const auto& c = r.path("top.c", "top.z");
    CHECK(c.hits.front().waiver.empty()); // expired waiver not applied
    CHECK_FALSE(c.waived);
    CHECK(c.status == AnalysisStatus::Violation);
    CHECK(r.cdc->stats.waivedHits == 1);
    REQUIRE(r.cdc->waivers.size() == 3);
    CHECK(r.cdc->waivers[0].uses == 1);
    CHECK(r.cdc->waivers[1].expired);
    CHECK(r.cdc->waivers[2].uses == 0);
}

TEST_CASE("Waiving a toggle rule hit leaves its event protocol in review", "[waiver][toggle]") {
    CdcResult result;
    auto& path = result.paths.emplace_back();
    path.syncType = SyncType::Toggle;
    path.syncStatus = SyncStatus::StructureRecognized;
    path.unverified.emplace_back("minimum event spacing");
    path.status = AnalysisStatus::Violation;
    auto& hit = path.hits.emplace_back();
    hit.ruleId = "CDC-004";
    hit.status = AnalysisStatus::Violation;

    CollectingDiagnosticSink sink;
    applyWaivers({waiver("W-1", "CDC-004")}, result, "2026-10-21", sink);

    CHECK(path.hits.front().waiver == "W-1");
    CHECK(path.waived);
    CHECK(path.status == AnalysisStatus::NeedsReview);
    CHECK(result.stats.waivedHits == 1);
}

TEST_CASE("Waiver by fingerprint and destination glob; partial waiver keeps the rest", "[waiver]") {
    auto r = test::cdc::analyze("module top(input clk_a, input clk_b, input clk_c, input x, input z, output y);\n"
                                "  reg a, c, s1, s2;\n"
                                "  always @(posedge clk_a) a <= x;\n"
                                "  always @(posedge clk_c) c <= z;\n"
                                "  always @(posedge clk_b) begin s1 <= a | c; s2 <= s1; end\n"
                                "  assign y = s2;\n"
                                "endmodule\n",
                                "set_clock_groups -asynchronous -group clk_a -group clk_b -group clk_c\n");
    const auto& p = r.path("top.a", "top.s1");
    REQUIRE(p.hits.size() == 2); // CDC-004 + CDC-009
    WaiverRecord byFp;
    byFp.id = "W-FP";
    byFp.fingerprint = p.fingerprint;
    byFp.rule = "CDC-009";
    byFp.reason = "test";
    WaiverRecord byDst = waiver("W-DST", "CDC-00?");
    byDst.destination = "top.s*";
    byDst.source = "top.c";
    CollectingDiagnosticSink sink;
    applyWaivers({byFp, byDst}, *r.cdc, "2026-10-21", sink);
    const auto& a = r.path("top.a", "top.s1");
    CHECK_FALSE(a.waived); // CDC-004 remains
    CHECK(a.status == AnalysisStatus::Violation);
    const auto& c = r.path("top.c", "top.s1");
    CHECK(c.waived); // both hits covered by W-DST (first matching waiver wins)
    CHECK(c.status == AnalysisStatus::Safe);
    CHECK(std::ranges::all_of(c.hits, [](const RuleHit& h) { return h.waiver == "W-DST"; }));
}

TEST_CASE("A fingerprint waiver requires verified endpoint dependencies", "[waiver]") {
    CdcPath path;
    path.fingerprint = "0123456789abcdef";
    path.status = AnalysisStatus::Violation;
    auto& hit = path.hits.emplace_back();
    hit.ruleId = "CDC-003";
    hit.status = AnalysisStatus::Violation;
    CdcResult result;
    result.paths.push_back(path);
    path.id = 1;
    path.fingerprintVerified = false;
    result.paths.push_back(std::move(path));

    auto record = waiver("W-FP", "CDC-003");
    record.fingerprint = result.paths.front().fingerprint;
    CollectingDiagnosticSink sink;
    applyWaivers({record}, result, "2026-10-21", sink);

    CHECK(result.paths[0].waived);
    CHECK_FALSE(result.paths[1].waived);
    CHECK(result.paths[1].status == AnalysisStatus::Violation);
    REQUIRE(result.waivers.size() == 1);
    CHECK(result.waivers[0].uses == 1);
}

TEST_CASE("Fingerprint and general waivers preserve first-match order", "[waiver]") {
    auto exact = [](std::string id, std::string rule, std::string fingerprint) {
        auto record = waiver(std::move(id), std::move(rule));
        record.fingerprint = std::move(fingerprint);
        return record;
    };
    auto expired = exact("expired", "CDC-001", "path");
    expired.expires = "2026-01-01";
    auto wrongSource = exact("wrong-source", "CDC-001", "path");
    wrongSource.source = "top.other";
    auto general = waiver("general", "CDC-*");

    CdcPath path;
    path.srcName = "top.launch";
    path.fingerprint = "path";
    path.hits.emplace_back().ruleId = "CDC-001";
    CdcResult result;
    result.paths.push_back(path);
    path.fingerprintVerified = false;
    result.paths.push_back(path);

    OutputCrossing output;
    output.fingerprint = "early";
    result.outputs.push_back(output);
    output.fingerprintVerified = false;
    result.outputs.push_back(output);
    output.fingerprint = "late";
    output.fingerprintVerified = true;
    result.outputs.push_back(output);

    CollectingDiagnosticSink sink;
    applyWaivers({expired, wrongSource, exact("path-match", "CDC-001", "path"),
                  exact("output-match", "CDC-OUTPUT-CLOCK", "early"), general,
                  exact("late-output", "CDC-OUTPUT-CLOCK", "late"), exact("late-path", "CDC-001", "path")},
                 result, "2026-10-21", sink);

    CHECK(result.paths[0].hits[0].waiver == "path-match");
    CHECK(result.paths[1].hits[0].waiver == "general");
    CHECK(result.outputs[0].waiver == "output-match");
    CHECK(result.outputs[1].waiver == "general");
    CHECK(result.outputs[2].waiver == "general");
    CHECK(result.stats.waivedHits == 5);
    REQUIRE(result.waivers.size() == 7);
    CHECK(result.waivers[4].uses == 3);
    CHECK(countCode(sink.diagnostics(), "WAIVER-EXPIRED") == 1);
    CHECK(countCode(sink.diagnostics(), "WAIVER-UNUSED") == 3);
}

TEST_CASE("Waiver file: valid entries are read, invalid ones reported", "[waiver][engine]") {
    const auto file = writeFile("opencdc_waivers_test.json",
                                "{\n"
                                "  \"format\": \"opencdc-waivers\",\n"
                                "  \"version\": 1,\n"
                                "  \"waivers\": [\n"
                                "    {\"id\": \"OK\", \"rule\": \"CDC-001\", \"reason\": \"fine\", \"expires\": \"2030-01-01\"},\n"
                                "    {\"id\": \"NOREASON\", \"rule\": \"CDC-001\"},\n"
                                "    {\"id\": \"ALL\", \"reason\": \"everything\"},\n"
                                "    {\"id\": \"BADDATE\", \"rule\": \"CDC-002\", \"reason\": \"x\", \"expires\": \"tomorrow\"},\n"
                                "    {\"id\": \"OK\", \"rule\": \"CDC-002\", \"reason\": \"duplicate\"},\n"
                                "    {\"id\": \"EXTRA\", \"rule\": \"CDC-003\", \"reason\": \"x\", \"color\": \"red\"}\n"
                                "  ]\n"
                                "}\n");
    CollectingDiagnosticSink sink;
    const auto out = engine::readProjectWaivers({file}, sink);
    const auto diags = sink.take();
    REQUIRE(out.size() == 1);
    CHECK(out[0].id == "EXTRA");
    CHECK(countCode(diags, "WAIVER-INVALID") == 5);
    std::vector<std::uint32_t> duplicateLines;
    for (const auto& d : diags)
        if (d.message.find("duplicate id") != std::string::npos)
            duplicateLines.push_back(d.location.line);
    CHECK(duplicateLines == std::vector<std::uint32_t>{5, 9});
    CHECK(countCode(diags, "WAIVER-SCHEMA") == 1); // unknown field (warning)
    std::filesystem::remove(file);

    const auto bad = writeFile("opencdc_waivers_bad.json", "{\"format\": \"other\"}");
    CHECK(engine::readProjectWaivers({bad}, sink).empty());
    std::filesystem::remove(bad);
    CHECK(countCode(sink.take(), "WAIVER-SCHEMA") == 1);
    CHECK(engine::readProjectWaivers({"/no/such/waivers.json"}, sink).empty());
    CHECK(countCode(sink.take(), "WAIVER-OPEN") == 1);
}

TEST_CASE("Project waiver conflicts keep distinct approvals and point to every definition", "[waiver][engine]") {
    test::TempDir dir;
    const auto first = dir.write("first.json", R"({
  "format": "opencdc-waivers", "version": 1,
  "waivers": [
    {"id": "W-1", "rule": "CDC-001", "reason": "first"},
    {
      "id": "KEEP", "rule": "CDC-002", "reason": "distinct"
    }
  ]
})");
    const auto second = dir.write("second.json", R"({
  "format": "opencdc-waivers", "version": 1,
  "waivers": [
    {"id": "W-\u0031", "rule": "CDC-002"}
  ]
})");
    CollectingDiagnosticSink sink;
    for (const auto& files : {std::vector{first, second}, std::vector{second, first}}) {
        const auto records = engine::readProjectWaivers(files, sink);
        REQUIRE(records.size() == 1);
        CHECK(records.front().id == "KEEP");
        CHECK(records.front().loc.line == 6);
        const auto diagnostics = sink.take();
        CHECK(countCode(diagnostics, "WAIVER-INVALID") == 3);
        for (const auto& here : files) {
            const auto d = std::ranges::find_if(diagnostics, [&](const Diagnostic& diagnostic) {
                return diagnostic.location.file == toUtf8(here) &&
                       diagnostic.message.find("duplicate id") != std::string::npos;
            });
            REQUIRE(d != diagnostics.end());
            CHECK(d->location.line == 4);
            CHECK(d->notes == std::vector{std::string("also defined at ") +
                                         toUtf8(here == first ? second : first) + ":4:1"});
        }
    }

    engine::ProjectConfig project;
    project.waivers = {first, second};
    const auto destination = dir.path() / "new.json";
    CHECK_FALSE(engine::addProjectWaiver(project, waiver("W-1", "CDC-003"), destination).error.empty());
    CHECK_FALSE(std::filesystem::exists(destination));
    CHECK(engine::addProjectWaiver(project, waiver("", "CDC-003"), destination).id == "W-2");
}

TEST_CASE("A repeated waiver path refers to one definition", "[waiver][engine]") {
    test::TempDir dir;
    const auto file = dir.write("w.json", R"({
  "format": "opencdc-waivers", "version": 1,
  "waivers": [{"id": "W-1", "rule": "CDC-001", "reason": "tested"}]
})");
    const auto relativeAlias = dir.path() / "." / "w.json";
    CollectingDiagnosticSink sink;
    REQUIRE(engine::readProjectWaivers({relativeAlias, file, file}, sink).size() == 1);
    CHECK(sink.take().empty());

#ifndef _WIN32
    const auto symlink = dir.path() / "linked.json";
    std::filesystem::create_symlink(file.filename(), symlink);
    REQUIRE(engine::readProjectWaivers({symlink, file}, sink).size() == 1);
    CHECK(sink.take().empty());
    CHECK(engine::removeWaiver(symlink, "W-1").empty());
    CHECK(std::filesystem::is_symlink(symlink));
    CHECK(engine::readProjectWaivers({file}, sink).empty());
    CHECK(sink.take().empty());
#endif
}

TEST_CASE("Session applies the project's waivers (cdc_advanced_waived example)", "[waiver][engine][example]") {
    auto cfg = engine::loadProjectFile(test::examplesDir() / "cdc_advanced" / "cdc_advanced_waived.ocdc.json");
    REQUIRE(cfg);
    REQUIRE(cfg.value().waivers.size() == 1);
    NullProgressSink progress;
    CancellationToken cancel;
    auto result = engine::AnalysisSession().run(cfg.value(), progress, cancel);
    REQUIRE(result->cdc);
    CHECK(result->waivedHits() == 3);
    CHECK(result->violations(Severity::Error) == 3);     // CDC-004 x2 and CDC-006 remain
    CHECK(result->pathsWithStatus(AnalysisStatus::PotentialRisk) == 1); // only a_kick (CDC-007)
    const auto it = std::ranges::find_if(result->stages, [](const auto& s) { return s.name == "Waiver application"; });
    REQUIRE(it != result->stages.end());
    CHECK(it->detail.find("3 rule hit(s) waived") != std::string::npos);
    auto j = nlohmann::json::parse(engine::toJson(*result));
    CHECK(j["summary"]["waivedHits"] == 3);
    REQUIRE(j["cdc"]["waivers"].size() == 2);
    CHECK(j["cdc"]["waivers"][0]["uses"] == 1);
    CHECK(j["cdc"]["waivers"][1]["uses"] == 2);
    bool waivedHit = false;
    for (const auto& p : j["cdc"]["paths"])
        for (const auto& h : p["ruleHits"])
            waivedHit = waivedHit || h["waiver"] == "W-CFG";
    CHECK(waivedHit);
}

TEST_CASE("Waivers cover output ports driven asynchronously (CDC-OUTPUT-CLOCK)", "[waiver][outputs]") {
    constexpr const char* kOut = "module top(input clk_a, input clk_b, input d, output qa, output qb);\n"
                                 "  reg ra, rb;\n"
                                 "  always @(posedge clk_a) ra <= d;\n"
                                 "  always @(posedge clk_b) rb <= d;\n"
                                 "  assign qa = ra;\n"
                                 "  assign qb = rb;\n"
                                 "endmodule\n";
    const std::string sdc = "create_clock -name a -period 10 [get_ports clk_a]\n"
                            "create_clock -name b -period 7 [get_ports clk_b]\n"
                            "create_clock -name c -period 9\n"
                            "set_clock_groups -asynchronous -group a -group b -group c\n"
                            "set_output_delay -clock c 1 [get_ports {qa qb}]\n";
    auto r = test::cdc::analyze(kOut, sdc);
    REQUIRE(r.cdc->outputs.size() == 2); // drivers of clock a and of clock b
    CHECK(countCode(r.diags, "CDC-OUTPUT-CLOCK") == 2);
    for (const auto& o : r.cdc->outputs)
        CHECK(o.fingerprint.size() == 16);

    // a waiver by destination port covers the record of clock b only
    CollectingDiagnosticSink sink;
    WaiverRecord w = waiver("W-OUT", "CDC-OUTPUT-CLOCK");
    w.destination = "top.qb";
    WaiverRecord other = waiver("W-RULE", "CDC-001"); // negative: another rule covers nothing here
    applyWaivers({w, other}, *r.cdc, "2026-10-27", sink);
    rules::reportOutputCrossings(*r.cdc, sink);
    const auto diags = sink.take();
    CHECK(countCode(diags, "CDC-OUTPUT-CLOCK") == 1);
    CHECK(countCode(diags, "WAIVER-UNUSED") == 1); // W-RULE
    CHECK(r.cdc->stats.outputCrossings == 1);
    REQUIRE(r.cdc->waivers.size() == 2);
    CHECK(r.cdc->waivers[0].uses == 1);
    const auto waived = std::ranges::count_if(r.cdc->outputs, [](const OutputCrossing& o) { return o.waiver == "W-OUT"; });
    CHECK(waived == 1);
    // by fingerprint
    auto r2 = test::cdc::analyze(kOut, sdc);
    WaiverRecord f = waiver("W-FP", "");
    f.fingerprint = r2.cdc->outputs.front().fingerprint;
    CollectingDiagnosticSink s2;
    applyWaivers({f}, *r2.cdc, "2026-10-27", s2);
    rules::reportOutputCrossings(*r2.cdc, s2);
    CHECK(countCode(s2.take(), "CDC-OUTPUT-CLOCK") == 1);
    // through a session: the records are in the JSON result, the waived one with its waiver
    test::TempDir dir;
    engine::ProjectConfig cfg;
    cfg.name = "out";
    cfg.top = "top";
    cfg.sources = {dir.write("t.v", kOut)};
    cfg.sourceLibraries = {""};
    cfg.constraints = {dir.write("c.sdc", sdc)};
    cfg.waivers = {dir.write("w.json", "{\"format\": \"opencdc-waivers\", \"version\": 1, \"waivers\": [{\"id\": "
                                       "\"W-OUT\", \"rule\": \"CDC-OUTPUT-CLOCK\", \"destination\": \"top.qb\", "
                                       "\"reason\": \"receiver synchronizes\"}]}")};
    engine::AnalysisSession session;
    NullProgressSink progress;
    CancellationToken cancel;
    auto res = session.run(cfg, progress, cancel);
    REQUIRE(res);
    CHECK(countCode(res->diagnostics, "CDC-OUTPUT-CLOCK") == 1);
    CHECK(countCode(res->diagnostics, "WAIVER-UNUSED") == 0);
    const auto j = nlohmann::json::parse(engine::toJson(*res));
    REQUIRE(j["cdc"].contains("outputCrossings"));
    CHECK(j["cdc"]["outputCrossings"].size() == 2);
    CHECK(j["cdc"]["stats"]["outputCrossings"] == 1);
}

TEST_CASE("output_ports example: one output reported, one waived, synchronized and same-clock outputs not",
          "[waiver][engine][example][outputs]") {
    auto cfg = engine::loadProjectFile(test::examplesDir() / "output_ports" / "output_ports.ocdc.json");
    REQUIRE(cfg);
    NullProgressSink progress;
    CancellationToken cancel;
    auto result = engine::AnalysisSession().run(cfg.value(), progress, cancel);
    REQUIRE(result->cdc);
    const auto& outs = result->cdc->outputs;
    REQUIRE(outs.size() == 2); // sys_flag and dbg_led; io_data and io_req are driven from clk_io
    for (const auto& o : outs) {
        REQUIRE(o.ports.size() == 1);
        CHECK(o.srcClock == "clk_sys");
        CHECK(o.outClock == "clk_io");
        CHECK(o.waiver == (o.ports.front() == "output_ports.dbg_led" ? "W-LED" : ""));
    }
    CHECK(countCode(result->diagnostics, "CDC-OUTPUT-CLOCK") == 1);
    CHECK(countCode(result->diagnostics, "WAIVER-UNUSED") == 0);
    CHECK(result->cdc->stats.outputCrossings == 1);
    CHECK(result->violations(Severity::Error) == 0); // the internal crossing is synchronized
}

TEST_CASE("appendWaiver: creates a file, appends keeping the file's entries, refuses invalid waivers",
          "[waiver][engine]") {
    test::TempDir dir;
    const auto file = dir.path() / "w.json";
    cdc::WaiverRecord w;
    w.id = "W-1";
    w.rule = "CDC-007";
    w.fingerprint = "0123456789abcdef";
    w.reason = "level";
    CHECK(engine::appendWaiver(file, w, {}).empty());
    CollectingDiagnosticSink sink;
    auto read = engine::readProjectWaivers({file}, sink);
    CHECK(sink.take().empty());
    REQUIRE(read.size() == 1);
    CHECK(read[0].fingerprint == "0123456789abcdef");
    CHECK(read[0].source.empty()); // fields left empty are not written

    // an existing file keeps its entries, field order and extra fields
    const auto own = dir.write("own.json", "{\"format\": \"opencdc-waivers\", \"version\": 1, \"note\": \"team file\",\n"
                                           " \"waivers\": [{\"reason\": \"r\", \"id\": \"A\", \"source\": \"top.x\"}]}\n");
    w.id = "B";
    CHECK(engine::appendWaiver(own, w, {"A"}).empty());
    const std::string text = [&] { // closed before the next write (Windows)
        std::ifstream in(own);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }();
    CHECK(text.find("\"note\": \"team file\"") != std::string::npos);
    CHECK(text.find("\"reason\": \"r\",\n      \"id\": \"A\"") != std::string::npos); // order kept
    read = engine::readProjectWaivers({own}, sink);
    CHECK(sink.take().empty());
    REQUIRE(read.size() == 2);
    CHECK(read[1].id == "B");

    // negatives: duplicate id (in the file, or elsewhere in the project), no
    // reason, no selector, bad date, not a waiver file
    w.id = "A";
    CHECK(engine::appendWaiver(own, w, {}).find("already exists") != std::string::npos);
    w.id = "C";
    CHECK(engine::appendWaiver(own, w, {"C"}).find("already exists") != std::string::npos);
    auto noReason = w;
    noReason.reason.clear();
    CHECK(!engine::appendWaiver(own, noReason, {}).empty());
    auto noSelector = w;
    noSelector.rule.clear();
    noSelector.fingerprint.clear();
    CHECK(!engine::appendWaiver(own, noSelector, {}).empty());
    auto badDate = w;
    badDate.expires = "2027-02-29";
    CHECK(!engine::appendWaiver(own, badDate, {}).empty());
    const auto other = dir.write("other.json", "{\"format\": \"opencdc-project\"}");
    CHECK(engine::appendWaiver(other, w, {}).find("not an OpenCDC waiver file") != std::string::npos);
    read = engine::readProjectWaivers({own}, sink);
    CHECK(read.size() == 2); // nothing was written by the refused calls

    CHECK(engine::nextWaiverId({}) == "W-1");
    CHECK(engine::nextWaiverId({"W-1", "W-2", "X"}) == "W-3");
}

TEST_CASE("A waiver made for one rule hit covers that path only (cdc_advanced, CDC-005 twice)",
          "[waiver][engine][example]") {
    test::TempDir dir;
    auto cfg = engine::loadProjectFile(test::examplesDir() / "cdc_advanced" / "cdc_advanced.ocdc.json");
    REQUIRE(cfg);
    cfg.value().projectFile = dir.path() / "p.ocdc.json"; // waivers.json goes next to it
    REQUIRE(cfg.value().waivers.empty());
    NullProgressSink progress;
    CancellationToken cancel;
    auto before = engine::AnalysisSession().run(cfg.value(), progress, cancel);
    REQUIRE(before->cdc);
    // the two CDC-005 hits (start and mode reconverge)
    std::vector<const cdc::CdcPath*> rc;
    for (const auto& p : before->cdc->paths)
        for (const auto& h : p.hits)
            if (h.ruleId == "CDC-005")
                rc.push_back(&p);
    REQUIRE(rc.size() == 2);
    const auto hit = std::ranges::find(rc[0]->hits, std::string("CDC-005"), &cdc::RuleHit::ruleId);
    auto w = engine::waiverFor(*rc[0], *hit);
    w.reason = "configuration phases";
    const auto added = engine::addProjectWaiver(cfg.value(), w);
    REQUIRE(added.error.empty());
    CHECK(added.id == "W-1");
    CHECK(added.projectChanged);
    CHECK(added.file == (dir.path() / "waivers.json").lexically_normal());
    REQUIRE(cfg.value().waivers.size() == 1);

    auto after = engine::AnalysisSession().run(cfg.value(), progress, cancel);
    REQUIRE(after->cdc);
    int waived = 0, open = 0;
    for (const auto& p : after->cdc->paths)
        for (const auto& h : p.hits)
            if (h.ruleId == "CDC-005")
                (h.waiver == "W-1" ? waived : open) += 1;
    CHECK(waived == 1); // this path
    CHECK(open == 1);   // negative: the other path with the same rule stays open
    CHECK(countCode(after->diagnostics, "WAIVER-UNUSED") == 0);

    // a second waiver goes to the same file with the next id; the project does not change
    auto w2 = w;
    w2.fingerprint = rc[1]->fingerprint;
    const auto again = engine::addProjectWaiver(cfg.value(), w2);
    REQUIRE(again.error.empty());
    CHECK(again.id == "W-2");
    CHECK(!again.projectChanged);
}

TEST_CASE("Duplicate JSON waiver fields invalidate the file and prevent edits", "[waiver][engine]") {
    constexpr auto duplicate = R"json({
  "format":"opencdc-waivers", "version":1,
  "waivers":[
    {"id":"W-EXPIRY","rule":"CDC-001","reason":"reviewed","expires":"2000-01-01","\u0065xpires":""},
    {"id":"W-OTHER","rule":"CDC-002","reason":"reviewed"}
  ]
}
)json";
    constexpr auto valid = R"json({
  "format":"opencdc-waivers", "version":1,
  "waivers":[
    {"id":"W-VALID","rule":"CDC-003","reason":"separate review","comment":[{"key":1},{"key":2}]}
  ]
}
)json";
    test::TempDir dir;
    const auto file = dir.write("duplicate.json", duplicate);
    const auto other = dir.write("valid.json", valid);
    CollectingDiagnosticSink sink;
    const auto collected = engine::readProjectWaivers({file, other}, sink);
    REQUIRE(collected.size() == 1);
    CHECK(collected.front().id == "W-VALID");
    const auto diagnostics = sink.take();
    REQUIRE(diagnostics.size() == 1);
    CHECK(diagnostics.front().code == "WAIVER-SCHEMA");
    CHECK(diagnostics.front().message.find("duplicate JSON field 'expires'") != std::string::npos);
    CHECK(diagnostics.front().location.line == 4);
    CHECK(diagnostics.front().location.column == 5);

    const auto draft = waiver("W-NEXT", "CDC-001");
    CHECK(engine::appendWaiver(file, draft, {}).find("duplicate JSON field 'expires'") != std::string::npos);
    CHECK(engine::updateWaiver(file, "W-EXPIRY", draft, {}).find("duplicate JSON field 'expires'") != std::string::npos);
    CHECK(engine::removeWaiver(file, "W-EXPIRY").find("duplicate JSON field 'expires'") != std::string::npos);
    std::ifstream stream(file, std::ios::binary);
    CHECK(std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()) == duplicate);
}

TEST_CASE("updateWaiver and removeWaiver edit one entry and keep the rest of the file", "[waiver][engine]") {
    test::TempDir dir;
    const auto file = dir.write("w.json", "{\"format\": \"opencdc-waivers\", \"version\": 1, \"waivers\": [\n"
                                          " {\"id\": \"A\", \"rule\": \"CDC-001\", \"reason\": \"a\", \"comment\": \"keep me\"},\n"
                                          " {\"id\": \"B\", \"source\": \"top.b*\", \"reason\": \"b\", \"author\": \"x\"}]}\n");
    auto readAll = [&] {
        CollectingDiagnosticSink sink;
        auto v = engine::readProjectWaivers({file}, sink);
        CHECK(sink.take().empty());
        return v;
    };
    auto a = readAll()[0];
    a.id = "A2";
    a.reason = "edited";
    a.expires = "2030-01-01";
    CHECK(engine::updateWaiver(file, "A", a, {"A", "B"}).empty());
    auto v = readAll();
    REQUIRE(v.size() == 2);
    CHECK(v[0].id == "A2"); // same position
    CHECK(v[0].reason == "edited");
    CHECK(v[0].expires == "2030-01-01");
    CHECK(v[0].rule == "CDC-001");
    // read and closed before the next write: Windows cannot replace a file that is open
    const std::string text = [&] {
        std::ifstream in(file);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }();
    CHECK(text.find("\"comment\": \"keep me\"") != std::string::npos);
    // a field cleared in the record is removed from the entry
    auto b = v[1];
    b.author.clear();
    CHECK(engine::updateWaiver(file, "B", b, {"A2", "B"}).empty());
    CHECK(readAll()[1].author.empty());

    // negatives: unknown id, an id another waiver has, no reason; the file is unchanged
    CHECK(engine::updateWaiver(file, "Z", b, {}).find("no waiver") != std::string::npos);
    auto clash = v[1];
    clash.id = "A2";
    CHECK(engine::updateWaiver(file, "B", clash, {"A2", "B"}).find("already exists") != std::string::npos);
    auto noReason = v[1];
    noReason.reason.clear();
    CHECK(!engine::updateWaiver(file, "B", noReason, {}).empty());
    CHECK(readAll()[1].reason == "b");

    CHECK(engine::removeWaiver(file, "A2").empty());
    v = readAll();
    REQUIRE(v.size() == 1);
    CHECK(v[0].id == "B");
    CHECK(engine::removeWaiver(file, "A2").find("no waiver") != std::string::npos);
    CHECK(readAll().size() == 1);
}

TEST_CASE("Checked waiver edits preserve the selected definition and its file", "[waiver][engine]") {
    namespace fs = std::filesystem;
    test::TempDir dir;
    const auto read = [](const fs::path& file) {
        CollectingDiagnosticSink sink;
        auto entries = engine::readProjectWaivers({file}, sink);
        REQUIRE(entries.size() == 1);
        REQUIRE(entries[0].revision);
        return std::move(entries[0]);
    };
    const auto contents = [](const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    const std::string original =
        R"({"format":"opencdc-waivers","version":1,"waivers":[{"id":"A","rule":"CDC-001","reason":"review","comment":{"team":"one","owner":"me"}}]})";
    const auto file = dir.write("waivers.json", original);
    const auto checkBlocked = [&](const fs::path& selected, const WaiverRecord& entry) {
        const auto before = contents(selected);
        REQUIRE_FALSE(before.empty());
        auto draft = entry;
        draft.reason = "draft review";
        CHECK(engine::updateWaiver(selected, "A", draft, {}, entry.revision).find("changed") != std::string::npos);
        CHECK(engine::removeWaiver(selected, "A", entry.revision).find("changed") != std::string::npos);
        CHECK(contents(selected) == before);
    };
    SECTION("auxiliary metadata changed") {
        const auto entry = read(file);
        auto external = nlohmann::json::parse(original);
        external["waivers"][0]["comment"]["owner"] = "reviewer";
        dir.write("waivers.json", external.dump());
        checkBlocked(file, entry);
    }
    SECTION("formatting and field order changed") {
        const auto entry = read(file);
        dir.write("waivers.json", nlohmann::json::parse(original).dump(4));
        auto draft = entry;
        draft.reason = "new review";
        REQUIRE(engine::updateWaiver(file, "A", draft, {}, entry.revision).empty());
        const auto updated = read(file);
        CHECK(updated.reason == draft.reason);
        CHECK(engine::removeWaiver(file, "A", updated.revision).empty());
    }
#if defined(__APPLE__)
    SECTION("a symlink was redirected to an identical definition in a different file") {
        const auto other = dir.write("other.json", original);
        const auto selected = dir.path() / "link.json";
        fs::create_symlink(file.filename(), selected);
        const auto entry = read(selected);
        fs::remove(selected);
        fs::create_symlink(other.filename(), selected);
        checkBlocked(selected, entry);
        CHECK(contents(file) == original);
        CHECK(contents(other) == original);
    }
#endif
}

TEST_CASE("Dates: days between two YYYY-MM-DD dates", "[waiver]") {
    CHECK(rules::daysBetween("2026-11-01", "2026-11-01") == 0);
    CHECK(rules::daysBetween("2026-11-01", "2026-12-01") == 30);
    CHECK(rules::daysBetween("2028-02-28", "2028-03-01") == 2); // leap year
    CHECK(rules::daysBetween("2027-02-28", "2027-03-01") == 1);
    CHECK(rules::daysBetween("2026-12-31", "2027-01-01") == 1);
    CHECK(rules::daysBetween("2027-01-01", "2026-12-31") == -1);
    CHECK(!rules::daysBetween("2026-13-01", "2026-12-01"));
    CHECK(!rules::daysBetween("2026-1-1", "2026-12-01"));
    CHECK(rules::isValidWaiverDate("2000-02-29"));
    CHECK_FALSE(rules::isValidWaiverDate("2100-02-29"));
    CHECK_FALSE(rules::isValidWaiverDate("2027-04-31"));
    CHECK_FALSE(rules::isValidWaiverDate("2027-01-00"));
}

TEST_CASE("Waivers about to expire are reported (WAIVER-EXPIRING)", "[waiver]") {
    auto r = test::cdc::analyze(kTwoBugs);
    auto make = [](const char* id, const char* expires) {
        WaiverRecord w = waiver(id, "CDC-00*");
        w.expires = expires;
        return w;
    };
    // today 2026-11-01, warn 30 days ahead
    CollectingDiagnosticSink sink;
    applyWaivers({make("SOON", "2026-11-20"), make("TODAY", "2026-11-01"), make("LATER", "2027-06-30"),
                  make("GONE", "2026-10-31"), make("NEVER", "")},
                 *r.cdc, "2026-11-01", sink, 30);
    const auto diags = sink.take();
    CHECK(countCode(diags, "WAIVER-EXPIRING") == 2); // SOON and TODAY
    CHECK(countCode(diags, "WAIVER-EXPIRED") == 1);  // GONE: expired, not "expiring"
    auto rec = [&](const std::string& id) {
        return *std::ranges::find(r.cdc->waivers, id, &WaiverRecord::id);
    };
    CHECK(rec("SOON").expiresInDays == 19);
    CHECK(rec("TODAY").expiresInDays == 0);
    CHECK(rec("LATER").expiresInDays == -1); // negative: too far ahead
    CHECK(rec("GONE").expiresInDays == -1);
    CHECK(rec("NEVER").expiresInDays == -1);
    CHECK(rec("SOON").uses + rec("TODAY").uses + rec("LATER").uses > 0); // still applied
    // 0 days: no warning
    auto r2 = test::cdc::analyze(kTwoBugs);
    CollectingDiagnosticSink s2;
    applyWaivers({make("SOON", "2026-11-20")}, *r2.cdc, "2026-11-01", s2, 0);
    CHECK(countCode(s2.take(), "WAIVER-EXPIRING") == 0);
}

TEST_CASE("Session: the project option sets how far ahead expiring waivers are reported", "[waiver][engine]") {
    // a date 5 days from now (UTC), as the session's "today" is
    const std::time_t t = std::time(nullptr) + 5 * 86400;
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char date[16];
    std::strftime(date, sizeof date, "%Y-%m-%d", &tm);
    test::TempDir dir;
    engine::ProjectConfig cfg;
    cfg.name = "exp";
    cfg.top = "top";
    cfg.sources = {dir.write("t.v", kTwoBugs)};
    cfg.sourceLibraries = {""};
    cfg.constraints = {dir.write("c.sdc", "create_clock -name a -period 10 [get_ports clk_a]\n"
                                          "create_clock -name b -period 7 [get_ports clk_b]\n"
                                          "set_clock_groups -asynchronous -group a -group b\n")};
    cfg.waivers = {dir.write("w.json", std::string("{\"format\": \"opencdc-waivers\", \"version\": 1, \"waivers\": "
                                                   "[{\"id\": \"W-SOON\", \"rule\": \"CDC-00*\", \"reason\": \"r\", "
                                                   "\"expires\": \"") +
                                           date + "\"}]}")};
    NullProgressSink progress;
    CancellationToken cancel;
    auto res = engine::AnalysisSession().run(cfg, progress, cancel); // default: 30 days
    REQUIRE(res->cdc);
    CHECK(countCode(res->diagnostics, "WAIVER-EXPIRING") == 1);
    REQUIRE(res->cdc->waivers.size() == 1);
    CHECK(res->cdc->waivers[0].expiresInDays >= 4); // 4 or 5 around midnight UTC
    CHECK(res->cdc->waivers[0].expiresInDays <= 5);
    const auto j = nlohmann::json::parse(engine::toJson(*res));
    CHECK(j["cdc"]["waivers"][0]["expiresInDays"] == res->cdc->waivers[0].expiresInDays);
    cfg.options.waiverExpiryWarningDays = 2; // negative: not within 2 days
    auto res2 = engine::AnalysisSession().run(cfg, progress, cancel);
    CHECK(countCode(res2->diagnostics, "WAIVER-EXPIRING") == 0);
    CHECK(res2->cdc->waivers[0].expiresInDays == -1);
}

TEST_CASE("Waiver and project files can be rewritten while another program has them open", "[waiver][engine]") {
    // an editor showing the file: on Windows the file cannot be renamed over
    // then, the write falls back to copying over it
    test::TempDir dir;
    const auto file = dir.write("w.json", "{\"format\": \"opencdc-waivers\", \"version\": 1, \"waivers\": "
                                          "[{\"id\": \"A\", \"rule\": \"CDC-001\", \"reason\": \"a\"}]}\n");
    std::ifstream holder(file); // stays open during the writes
    REQUIRE(holder);
    cdc::WaiverRecord b;
    b.id = "B";
    b.rule = "CDC-002";
    b.reason = "b";
    CHECK(engine::appendWaiver(file, b, {"A"}).empty());
    b.reason = "b2";
    CHECK(engine::updateWaiver(file, "B", b, {"A", "B"}).empty());
    CHECK(engine::removeWaiver(file, "A").empty());
    CollectingDiagnosticSink sink;
    const auto v = engine::readProjectWaivers({file}, sink);
    REQUIRE(v.size() == 1);
    CHECK(v[0].reason == "b2");
    CHECK(!std::filesystem::exists(file.string() + ".tmp"));

    engine::ProjectConfig cfg;
    cfg.name = "p";
    cfg.sources = {dir.path() / "a.v"};
    cfg.sourceLibraries = {""};
    const auto pf = dir.path() / "p.ocdc.json";
    REQUIRE(!engine::saveProjectFile(cfg, pf));
    std::ifstream projectHolder(pf);
    cfg.waivers = {file};
    CHECK(!engine::saveProjectFile(cfg, pf));
    auto back = engine::loadProjectFile(pf);
    REQUIRE(back);
    CHECK(back.value().waivers.size() == 1);
}
