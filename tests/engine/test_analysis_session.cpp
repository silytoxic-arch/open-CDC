#include "engine/Acceptance.h"
#include "engine/AnalysisSession.h"
#include "engine/ResultJson.h"

#include "../TestUtil.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <mutex>
#include <vector>

using namespace opencdc;
using namespace opencdc::engine;

namespace {

ProjectConfig smokeProject() {
    auto r = loadProjectFile(test::examplesDir() / "smoke" / "smoke.ocdc.json");
    REQUIRE(r.ok());
    return r.value();
}

class RecordingProgress final : public ProgressSink {
public:
    void update(std::string_view stage, double fraction) override {
        std::lock_guard lock(mutex_);
        events.emplace_back(std::string(stage), fraction);
    }
    std::vector<std::pair<std::string, double>> events;

private:
    std::mutex mutex_;
};

class CancelAtStage final : public ProgressSink {
public:
    CancelAtStage(CancellationToken& cancel, std::string_view target) : cancel_(cancel), target_(target) {}
    void update(std::string_view stage, double) override {
        if (stage == target_)
            cancel_.cancel();
    }

private:
    CancellationToken& cancel_;
    std::string_view target_;
};

/// Frontend stub used to test the session independently of slang.
class FailingFrontend final : public frontend::IFrontend {
public:
    Result<frontend::FrontendOutput> elaborate(const frontend::FrontendInput&, DiagnosticSink&) override {
        return Diagnostic{"FE-STUB", Severity::Error, "stub failure", {}, {}};
    }
};

const StageReport* findStage(const AnalysisResult& r, std::string_view prefix) {
    auto it = std::ranges::find_if(r.stages, [&](const StageReport& s) { return s.name.starts_with(prefix); });
    return it == r.stages.end() ? nullptr : &*it;
}

} // namespace

TEST_CASE("Session elaborates the smoke project and marks pending stages", "[engine][session]") {
    RecordingProgress progress;
    CancellationToken cancel;
    AnalysisSession session;
    auto result = session.run(smokeProject(), progress, cancel);

    REQUIRE(result);
    REQUIRE(result->elaboration.has_value());
    CHECK_FALSE(result->hasErrors());
    CHECK(result->elaboration->instanceCount == 8);

    const auto* fe = findStage(*result, "Parse & elaborate");
    REQUIRE(fe);
    CHECK(fe->status == StageStatus::Completed);

    const auto* cdc = findStage(*result, "CDC path analysis");
    REQUIRE(cdc);
    CHECK(cdc->status == StageStatus::Completed);
    const auto* adv = findStage(*result, "Advanced CDC analysis");
    REQUIRE(adv);
    CHECK(adv->status == StageStatus::Completed);
    // Every stage of the architecture is implemented now.
    CHECK(std::ranges::none_of(result->stages,
                               [](const auto& s) { return s.status == StageStatus::NotImplemented; }));
    const auto* waivers = findStage(*result, "Waiver application");
    REQUIRE(waivers);
    CHECK(waivers->status == StageStatus::Completed);
    REQUIRE(result->cdc);
    CHECK(result->pathsWithStatus(cdc::AnalysisStatus::PotentialRisk) == 1); // rst_b_n (CDC-006)
    CHECK(result->pathsWithStatus(cdc::AnalysisStatus::NeedsReview) == 4);   // status[3:0] (CDC-008)

    REQUIRE(progress.events.size() >= 2);
    CHECK(progress.events.back().second == 1.0);
}

TEST_CASE("Session reports a missing constraint file", "[engine][session]") {
    auto cfg = smokeProject();
    cfg.constraints = {test::examplesDir() / "smoke" / "no_such.sdc"};
    NullProgressSink progress;
    CancellationToken cancel;
    auto result = AnalysisSession().run(cfg, progress, cancel);
    auto it = std::ranges::find(result->diagnostics, std::string("CON-OPEN"), &Diagnostic::code);
    REQUIRE(it != result->diagnostics.end());
    CHECK(it->severity == Severity::Error);
    CHECK(findStage(*result, "Constraint reading")->status == StageStatus::Failed);
    REQUIRE(result->clocks); // clock analysis still runs without the file
}

TEST_CASE("Session runs clock analysis with the project constraints", "[engine][session]") {
    NullProgressSink progress;
    CancellationToken cancel;
    auto result = AnalysisSession().run(smokeProject(), progress, cancel);
    REQUIRE(result->clocks);
    const auto& cm = *result->clocks;
    REQUIRE(cm.clocks.size() == 2);
    auto a = cm.find("clk_a");
    auto b = cm.find("clk_b");
    REQUIRE(a);
    REQUIRE(b);
    CHECK(cm.relation(*a, *b) == clock::ClockRelation::Asynchronous);
    CHECK(cm.clock(*b).periodNs == 6.4);
    CHECK(cm.clock(*a).registers() == 4);
    CHECK(cm.clock(*b).registers() == 11);
    CHECK(findStage(*result, "Clock domain analysis")->status == StageStatus::Completed);
    CHECK(findStage(*result, "Constraint reading")->status == StageStatus::Completed);
    // set_false_path -from [get_ports rst_b_n]: a path exception from an input
    CHECK(result->constraints->pathExceptions.size() == 1);
    CHECK_FALSE(result->constraints->ignoredCommands.contains("set_false_path"));
}

TEST_CASE("Session honours a cancelled token", "[engine][session]") {
    NullProgressSink progress;
    CancellationToken cancel;
    cancel.cancel();
    auto result = AnalysisSession().run(smokeProject(), progress, cancel);
    CHECK_FALSE(result->elaboration.has_value());
    const auto* fe = findStage(*result, "Parse & elaborate");
    REQUIRE(fe);
    CHECK(fe->status == StageStatus::Cancelled);
}

TEST_CASE("Cancellation stops the frontend, constraints and clocks at their entry boundaries", "[engine][session]") {
    const auto target = GENERATE("Parse & elaborate (frontend)", "Constraint reading (SDC/XDC subset)",
                                 "Clock domain analysis");
    const auto project = smokeProject();
    AnalysisSession session;
    CancellationToken cancel;
    CancelAtStage progress(cancel, target);
    const auto result = session.run(project, progress, cancel);
    REQUIRE(result->wasCancelled());
    CHECK_FALSE(result->clocks);
    CHECK_FALSE(result->cdc);
    CHECK(static_cast<bool>(result->design) == (std::string_view(target) != "Parse & elaborate (frontend)"));
    CHECK(static_cast<bool>(result->constraints) == (std::string_view(target) == "Clock domain analysis"));
    const auto* stopped = findStage(*result, target);
    REQUIRE(stopped);
    CHECK(stopped->status == StageStatus::Cancelled);
    CHECK(std::ranges::count(result->stages, std::string(target), &StageReport::name) == 1);
    CHECK_FALSE(evaluateAcceptance(*result).passed());

    CancellationToken retryToken;
    NullProgressSink retryProgress;
    const auto retry = session.run(project, retryProgress, retryToken);
    CHECK_FALSE(retry->wasCancelled());
    REQUIRE(retry->cdc);
    CHECK_FALSE(retry->cdc->paths.empty());
}

TEST_CASE("A cancelled frontend cannot publish partial diagnostics", "[engine][session]") {
    class CancelWhileElaborating final : public frontend::IFrontend {
    public:
        explicit CancelWhileElaborating(CancellationToken& cancel) : cancel_(cancel) {}
        Result<frontend::FrontendOutput> elaborate(const frontend::FrontendInput& input,
                                                    DiagnosticSink& sink) override {
            REQUIRE(input.cancellation == &cancel_);
            sink.report({"FE-TEST-PARTIAL", Severity::Warning, "unfinished diagnostic", {}, {}});
            cancel_.cancel();
            input.checkpoint();
            return frontend::FrontendOutput{};
        }

    private:
        CancellationToken& cancel_;
    };

    CancellationToken cancel;
    NullProgressSink progress;
    AnalysisSession session(std::make_unique<CancelWhileElaborating>(cancel));
    auto project = smokeProject();
    project.importNotes.push_back({"PRJ-TEST-NOTE", Severity::Info, "retained import note", {}, {}});
    const auto result = session.run(project, progress, cancel);
    CHECK(result->wasCancelled());
    CHECK_FALSE(result->elaboration);
    REQUIRE(result->diagnostics.size() == 1);
    CHECK(result->diagnostics.front().code == "PRJ-TEST-NOTE");
}

TEST_CASE("Cancellation with clocks available discards unfinished CDC and allows a fresh run", "[engine][session]") {
    const auto cancelledStage = GENERATE("CDC path analysis", "CDC rule checks", "Waiver application");
    const auto project = smokeProject();
    AnalysisSession session;
    CancellationToken cancel;
    CancelAtStage progress(cancel, cancelledStage);
    const auto cancelled = session.run(project, progress, cancel);
    REQUIRE(cancelled->wasCancelled());
    CHECK(cancelled->clocks);
    CHECK_FALSE(cancelled->cdc);

    const auto* stage = findStage(*cancelled, cancelledStage);
    REQUIRE(stage);
    CHECK(stage->status == StageStatus::Cancelled);
    CHECK(std::ranges::count(cancelled->stages, std::string(cancelledStage), &StageReport::name) == 1);
    const auto* cdcStage = findStage(*cancelled, "CDC path analysis");
    REQUIRE(cdcStage);
    CHECK(cdcStage->status == (stage == cdcStage ? StageStatus::Cancelled : StageStatus::Completed));
    REQUIRE(findStage(*cancelled, "Waiver application"));
    CHECK(findStage(*cancelled, "Waiver application")->status == StageStatus::Cancelled);
    CHECK_FALSE(evaluateAcceptance(*cancelled).passed());
    const auto report = nlohmann::json::parse(toJson(*cancelled));
    CHECK(report["cdcAnalysisAvailable"] == false);

    CancellationToken retryToken;
    NullProgressSink retryProgress;
    const auto retry = session.run(project, retryProgress, retryToken);
    CHECK_FALSE(retry->wasCancelled());
    REQUIRE(retry->cdc);
    CHECK_FALSE(retry->cdc->paths.empty());
}

TEST_CASE("Session reports frontend failure", "[engine][session]") {
    NullProgressSink progress;
    CancellationToken cancel;
    AnalysisSession session(std::make_unique<FailingFrontend>());
    auto result = session.run(smokeProject(), progress, cancel);
    CHECK(result->hasErrors());
    CHECK_FALSE(result->elaboration.has_value());
    REQUIRE_FALSE(result->diagnostics.empty());
    CHECK(result->diagnostics.front().code == "FE-STUB");
    CHECK(findStage(*result, "Parse & elaborate")->status == StageStatus::Failed);
}

TEST_CASE("Result JSON contains the elaborated hierarchy", "[engine][json]") {
    NullProgressSink progress;
    CancellationToken cancel;
    auto result = AnalysisSession().run(smokeProject(), progress, cancel);
    auto j = nlohmann::json::parse(toJson(*result));

    CHECK(j["format"] == kResultFormatName);
    CHECK(j["formatVersion"] == 2);
    CHECK(j["cdcAnalysisAvailable"] == true);
    // Stage-5 CDC fields.
    REQUIRE(j["cdc"]["structures"].size() == 6);
    CHECK(j["cdc"]["structures"][0]["type"] == "qualified-data");
    CHECK(j["cdc"]["stats"]["asyncResetCrossings"] == 11);
    CHECK(j["summary"]["pathsPotentialRisk"] == 1);
    CHECK(j["summary"]["pathsNeedReview"] == 4);
    bool resetPath = false;
    for (const auto& p : j["cdc"]["paths"]) {
        CHECK(p.contains("reconvergences"));
        CHECK(p.contains("splitWith"));
        if (p["pin"] == "async-reset") {
            resetPath = true;
            CHECK(p["sourceUnclocked"] == true);
            CHECK(p["groupSize"] == 11);
            CHECK(p["ruleHits"][0]["rule"] == "CDC-006");
        }
        else {
            CHECK(p["structure"].is_number());
        }
    }
    CHECK(resetPath);
    CHECK(j["project"]["name"] == "smoke");
    CHECK(j["summary"]["errors"] == 0);
    REQUIRE(j["elaboration"]["hierarchy"].size() == 1);
    const auto& top = j["elaboration"]["hierarchy"][0];
    CHECK(top["definition"] == "top");
    CHECK(top["children"].size() == 2);
    CHECK(j["elaboration"]["instanceCount"] == 8);

    // RTL section: flattened registers with clock and reset.
    REQUIRE(j["rtl"].is_object());
    CHECK(j["rtl"]["stats"]["registers"] == 15);
    CHECK(j["rtl"]["unsupported"].empty());
    bool found = false;
    for (const auto& reg : j["rtl"]["registers"]) {
        if (reg["instance"] == "top.u_rx.u_valid_sync" && reg["q"] == "meta") {
            found = true;
            CHECK(reg["clock"] == "clk");
            CHECK(reg["edge"] == "posedge");
            CHECK(reg["asyncResets"][0]["signal"] == "rst_n");
            CHECK(reg["asyncResets"][0]["activeHigh"] == false);
            CHECK(reg["enable"].is_null());
            CHECK(reg["domain"]["status"] == "resolved");
            CHECK(reg["domain"]["clocks"][0]["clock"] == "clk_b");
        }
    }
    CHECK(found);

    REQUIRE(j["clockAnalysis"].is_object());
    CHECK(j["clockAnalysis"]["clocks"].size() == 2);
    CHECK(j["clockAnalysis"]["relations"][0]["relation"] == "asynchronous");
    CHECK(j["clockAnalysis"]["unknownRelationPolicy"] == "report");
    CHECK(j["clockAnalysis"]["constraints"]["pathExceptions"] == 1);
    CHECK(j["clockAnalysis"]["constraints"]["clockExceptions"] == 0);
    CHECK_FALSE(j["clockAnalysis"]["constraints"]["ignoredCommands"].contains("set_false_path"));
}

TEST_CASE("Streamed JSON hierarchy and structures preserve serialized values and layout", "[engine][json]") {
    using nlohmann::json;
    AnalysisResult result;
    auto& elaboration = result.elaboration.emplace();
    elaboration.instanceCount = 3;
    const std::string name = "节点 \"quoted\"\n" + std::string(70 * 1024, 'a');
    elaboration.topInstances = {
        {"top", "board", "top", {}, {{name, "\xff", "top.child", {"board.sv", 18, 4}, {}}}},
        {"other", "board", "other", {}, {}},
    };
    auto cdc = std::make_shared<cdc::CdcResult>();
    cdc->structures.resize(2);
    cdc->structures[0].id = 5;
    cdc->structures[0].registers = {"top.meta", "top.sync"};
    cdc->structures[0].notes = {"note\nwith a newline"};
    cdc->structures[1].id = 6;
    result.cdc = cdc;

    const auto indent = GENERATE(-1, 0, 2, 4);
    const auto text = toJson(result, indent);
    const auto report = json::parse(text);
    const auto canonical = nlohmann::ordered_json::parse(text).dump(indent);
    const auto offset = static_cast<std::size_t>(std::ranges::mismatch(text, canonical).in1 - text.begin());
    INFO("Actual fragment: " << text.substr(offset, 32));
    INFO("Expected fragment: " << canonical.substr(offset, 32));
    CHECK(offset == text.size());
    CHECK(text.size() == canonical.size());
    const auto& hierarchy = report.at("elaboration").at("hierarchy");
    REQUIRE(hierarchy.size() == 2);
    CHECK(hierarchy[1].at("children") == json::array());
    const auto& child = hierarchy[0].at("children").at(0);
    CHECK(child.at("name") == name);
    CHECK(child.at("definition") == "\xef\xbf\xbd");
    CHECK(child.at("location") == json{{"file", "board.sv"}, {"line", 18}, {"column", 4}});
    const auto& structures = report.at("cdc").at("structures");
    REQUIRE(structures.size() == 2);
    CHECK(structures[0].at("id") == 5);
    CHECK(structures[0].at("registers") == json::array({"top.meta", "top.sync"}));
    CHECK(structures[0].at("notes") == json::array({"note\nwith a newline"}));
    CHECK(structures[1].at("id") == 6);
}

TEST_CASE("Streamed clock JSON preserves pair order and directional evidence", "[engine][json]") {
    using nlohmann::json;
    using clock::ClockId;
    using clock::ClockRelation;
    AnalysisResult result;
    CHECK(json::parse(toJson(result)).at("clockAnalysis").is_null());
    result.diagnostics = {
        {"CLK-TEST", Severity::Info, "Different evidence for each direction", {"board.sdc", 7, 5}, {"证据\n第二行"}},
        {"CLK-OTHER", Severity::Warning, "Another finding", {}, {}},
    };
    auto model = std::make_shared<clock::ClockModel>();
    for (const char* name : {"launch", "capture", "other"})
        model->clocks.emplace_back().name = name;
    model->initRelations();
    const ClockId a{0}, b{1}, c{2};
    model->setDirectionalRelation(a, b, ClockRelation::Synchronous, "forward reference");
    model->setDirectionalRelation(b, a, ClockRelation::Synchronous, "reverse reference");
    model->setRelation(a, c, ClockRelation::Asynchronous, "declared groups");
    model->setDirectionalRelation(c, b, ClockRelation::Exclusive, "reverse exception");
    result.clocks = model;

    const auto indent = GENERATE(-1, 2, 4);
    const auto serialized = toJson(result, indent);
    const auto report = json::parse(serialized);
    CHECK(serialized == report.dump(indent));
    const auto& analysis = report.at("clockAnalysis");
    CHECK_FALSE(analysis.contains("constraints"));
    const auto& pairs = analysis.at("relations");
    REQUIRE(pairs.size() == 3);
    CHECK(pairs[0] == json{{"a", "launch"}, {"b", "capture"}, {"relation", "synchronous"},
                           {"reason", "forward reference"}, {"reverseRelation", "synchronous"},
                           {"reverseReason", "reverse reference"}});
    CHECK(pairs[1] == json{{"a", "launch"}, {"b", "other"}, {"relation", "asynchronous"},
                           {"reason", "declared groups"}});
    CHECK(pairs[2] == json{{"a", "capture"}, {"b", "other"}, {"relation", "unknown"},
                           {"reason", ""}, {"reverseRelation", "exclusive"}, {"reverseReason", "reverse exception"}});
    const auto& diagnostics = report.at("diagnostics");
    REQUIRE(diagnostics.size() == 2);
    CHECK(diagnostics[0].at("location") == json{{"file", "board.sdc"}, {"line", 7}, {"column", 5}});
    CHECK(diagnostics[0].at("notes") == json::array({"证据\n第二行"}));
    CHECK(diagnostics[1].at("code") == "CLK-OTHER");
    CHECK(diagnostics[1].at("location").is_null());

    auto singleton = std::make_shared<clock::ClockModel>();
    singleton->clocks.emplace_back().name = "only";
    singleton->initRelations();
    result.clocks = singleton;
    CHECK(json::parse(toJson(result)).at("clockAnalysis").at("relations").empty());
}

TEST_CASE("Session reports the RTL extraction stage", "[engine][session]") {
    NullProgressSink progress;
    CancellationToken cancel;
    auto result = AnalysisSession().run(smokeProject(), progress, cancel);
    REQUIRE(result->design);
    const auto* rtl = findStage(*result, "RTL extraction");
    REQUIRE(rtl);
    CHECK(rtl->status == StageStatus::Completed);
    CHECK(rtl->detail.find("15 registers") != std::string::npos);
}
