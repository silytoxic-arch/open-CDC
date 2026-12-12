// Crossings summarized per clock pair (stage 16): counts in the CLI, the
// HTML report and the JSON result.

#include "../TestUtil.h"
#include "engine/AnalysisSession.h"
#include "engine/ClockPairs.h"
#include "engine/Report.h"
#include "engine/ResultJson.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace opencdc;

TEST_CASE("Clock pair summary of the CDC paths", "[engine][pairs]") {
    test::TempDir dir;
    engine::ProjectConfig cfg;
    cfg.name = "pairs";
    cfg.top = "top";
    cfg.sources = {dir.write("t.v",
                             "module top(input clk_a, input clk_b, input clk_c, input d, output reg q1, output reg q2,\n"
                             "           output reg q3);\n"
                             "  reg a, b1, b2, c1;\n"
                             "  always @(posedge clk_a) a <= d;\n"
                             "  always @(posedge clk_b) begin b1 <= a; b2 <= b1; q1 <= b2; q2 <= a; end\n"
                             "  always @(posedge clk_c) begin c1 <= a; q3 <= c1; end\n"
                             "endmodule\n")};
    cfg.sourceLibraries = {""};
    cfg.constraints = {dir.write("c.sdc", "create_clock -name clk_a -period 10 [get_ports clk_a]\n"
                                          "create_clock -name clk_b -period 7 [get_ports clk_b]\n"
                                          "create_clock -name clk_c -period 5 [get_ports clk_c]\n"
                                          "set_clock_groups -asynchronous -group clk_a -group clk_b\n")};
    engine::AnalysisSession session;
    NullProgressSink progress;
    CancellationToken cancel;
    const auto r = session.run(cfg, progress, cancel);
    REQUIRE(r->cdc);
    const auto pairs = engine::summarizeClockPairs(*r);
    REQUIRE(pairs.size() == 2);
    // busiest pair first: clk_a -> clk_b has the synchronizer and the unsynchronized capture
    CHECK(pairs[0].srcClock == "clk_a");
    CHECK(pairs[0].dstClock == "clk_b");
    CHECK(pairs[0].relation == "asynchronous");
    CHECK(pairs[0].paths == 2);
    CHECK(pairs[0].synchronized == 1);
    CHECK(pairs[0].violations + pairs[0].potentialRisk == 1);
    CHECK(pairs[1].dstClock == "clk_c");
    CHECK(pairs[1].relation == "unknown");
    CHECK(pairs[1].needsReview == 1);

    const std::string html = engine::toHtmlReport(*r);
    CHECK(html.find("Crossings by clock pair") != std::string::npos);
    const std::string json = engine::toJson(*r);
    CHECK(json.find("\"clockPairs\"") != std::string::npos);
    CHECK(json.find("\"needsReview\": 1") != std::string::npos);

    // negative: no CDC analysis, no pairs
    engine::AnalysisResult empty;
    CHECK(engine::summarizeClockPairs(empty).empty());
}

TEST_CASE("Clock pair summary keeps relation, direction and edge labels", "[engine][pairs]") {
    cdc::CdcResult result;
    const auto add = [&](const char* source, const char* destination, clock::ClockRelation relation,
                         cdc::AnalysisStatus status) {
        cdc::CdcPath path;
        path.srcClockName = source;
        path.dstClockName = destination;
        path.relation = relation;
        path.status = status;
        result.paths.push_back(std::move(path));
    };
    using clock::ClockRelation;
    using cdc::AnalysisStatus;
    add("A", "B", ClockRelation::Unknown, AnalysisStatus::NeedsReview);
    add("B", "A", ClockRelation::Unknown, AnalysisStatus::NeedsReview);
    add("A", "B", ClockRelation::Asynchronous, AnalysisStatus::Violation);
    add("A (negedge)", "B", ClockRelation::Asynchronous, AnalysisStatus::PotentialRisk);
    add("A", "B", ClockRelation::Asynchronous, AnalysisStatus::Safe);

    const auto pairs = engine::summarizeClockPairs(result);
    REQUIRE(pairs.size() == 4);
    CHECK(pairs[0].matches(result.paths[2]));
    CHECK(pairs[0].matches(result.paths[4]));
    CHECK(pairs[0].paths == 2);
    CHECK(pairs[0].violations == 1);
    CHECK(pairs[0].needsReview == 0);
    CHECK(pairs[1].matches(result.paths[0]));
    CHECK(pairs[1].paths == 1);
    CHECK(pairs[1].needsReview == 1);
    CHECK(pairs[1].violations == 0);
    CHECK(pairs[2].matches(result.paths[3]));
    CHECK(pairs[2].potentialRisk == 1);
    CHECK(pairs[3].matches(result.paths[1]));
    for (const auto& path : result.paths) {
        std::size_t matches = 0;
        for (const auto& group : pairs)
            matches += group.matches(path) ? 1u : 0u;
        CHECK(matches == 1);
    }
}

TEST_CASE("A clock matrix cell counts paths by directed domain ID", "[engine][pairs]") {
    using clock::ClockId;
    const engine::ClockDomainPair target{ClockId{0}, ClockId{1}};
    const engine::ClockDomainPair reverse{target.capture, target.launch};
    cdc::CdcResult result;
    cdc::CdcPath path;
    path.srcClock = {target.launch, ir::Edge::Pos};
    path.dstClock = {target.capture, ir::Edge::Pos};
    path.relation = clock::ClockRelation::Unknown;
    path.srcClockName = "A";
    path.dstClockName = "B";
    result.paths.push_back(path);

    path.srcClock.edge = ir::Edge::Neg;
    path.relation = clock::ClockRelation::Asynchronous;
    path.srcClockName = "A (negedge)";
    result.paths.push_back(path);

    path.srcClockName = "A";
    path.srcClock.clock = ClockId{2}; // same display name, different physical clock
    result.paths.push_back(path);
    path.srcClock.clock = reverse.launch;
    path.dstClock.clock = reverse.capture;
    result.paths.push_back(path);

    path.srcClock.clock = target.launch;
    path.dstClock.clock = target.capture;
    path.srcUnclocked = true;
    result.paths.push_back(path); // unused launch ID on an asynchronous reset
    path.srcUnclocked = false;
    path.dstClock.clock = {};
    result.paths.push_back(path);

    const auto counts = engine::countClockDomainPaths(result);
    CHECK(counts.size() == 3);
    CHECK(counts.at(target) == 2);
    CHECK(counts.at(reverse) == 1);
    CHECK(target.matches(result.paths[0]));
    CHECK(target.matches(result.paths[1]));
    for (std::size_t index = 2; index < result.paths.size(); ++index)
        CHECK_FALSE(target.matches(result.paths[index]));
}

TEST_CASE("Clock review counts keep protocol assumptions independent of rule verdicts", "[engine][pairs][review]") {
    auto crossings = std::make_shared<cdc::CdcResult>();
    for (const auto status : {cdc::AnalysisStatus::Safe, cdc::AnalysisStatus::Safe,
                             cdc::AnalysisStatus::PotentialRisk, cdc::AnalysisStatus::Violation}) {
        cdc::CdcPath path;
        path.srcClockName = "A";
        path.dstClockName = "B";
        path.status = status;
        crossings->paths.push_back(path);
    }
    crossings->paths[1].waived = true;
    crossings->paths[1].unverified.push_back("source hold time needs review");
    engine::AnalysisResult result;
    result.cdc = crossings;
    CHECK(result.pathsWithStatus(cdc::AnalysisStatus::Safe) == 2);
    CHECK(result.pathsWithReviewStatus(cdc::AnalysisStatus::Safe) == 1);
    CHECK(result.pathsWithReviewStatus(cdc::AnalysisStatus::NeedsReview) == 1);
    const auto raw = engine::summarizeClockPairs(result);
    const auto review = engine::summarizeClockPairsForReview(result);
    REQUIRE(raw.size() == 1);
    REQUIRE(review.size() == 1);
    CHECK(raw[0].needsReview == 0);
    CHECK(review[0].needsReview == 1);
    CHECK(review[0].paths == raw[0].paths);
    CHECK(review[0].potentialRisk == raw[0].potentialRisk);
    CHECK(review[0].violations == raw[0].violations);
    CHECK(crossings->paths[1].status == cdc::AnalysisStatus::Safe);
    engine::AnalysisResult missing;
    CHECK(missing.pathsWithReviewStatus(cdc::AnalysisStatus::Safe) == 0);
    CHECK(engine::summarizeClockPairsForReview(missing).empty());
}
