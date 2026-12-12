#include "constraints/Nextpnr.h"
#include "core/Diagnostic.h"
#include "core/Progress.h"
#include "engine/AnalysisSession.h"
#include "engine/ProjectConfig.h"
#include "engine/SdcSuggest.h"

#include "../TestUtil.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <locale>

using namespace opencdc;

namespace {

std::shared_ptr<const engine::AnalysisResult> run(const engine::ProjectConfig& cfg) {
    engine::AnalysisSession session;
    NullProgressSink progress;
    CancellationToken cancel;
    auto r = session.run(cfg, progress, cancel);
    REQUIRE(r);
    for (const auto& d : r->diagnostics)
        UNSCOPED_INFO(format(d));
    return r;
}

std::size_t count(const engine::AnalysisResult& r, std::string_view code) {
    return static_cast<std::size_t>(
        std::ranges::count_if(r.diagnostics, [&](const Diagnostic& d) { return d.code == code; }));
}

const clock::Clock* clockNamed(const engine::AnalysisResult& r, std::string_view name) {
    for (const auto& c : r.clocks->clocks)
        if (c.name == name)
            return &c;
    return nullptr;
}

} // namespace

TEST_CASE("nextpnr files: the readers recognize .pcf and .py", "[constraints][nextpnr]") {
    using namespace constraints;
    CHECK(isPcfFile("icecam.pcf"));
    CHECK(isPcfFile("BOARD.PCF"));
    CHECK_FALSE(isPcfFile("board.lpf"));
    CHECK(isNextpnrScript("constraints.py"));
    CHECK_FALSE(isNextpnrScript("constraints.pyc"));
}

TEST_CASE("nextpnr files: set_frequency and ctx.addClock become clocks", "[constraints][nextpnr]") {
    using namespace constraints;
    CollectingDiagnosticSink sink;
    const auto pcf = pcfClocks("set_io clk 35 # board clock\nset_frequency clk 12\nset_frequency u_pll.clk_o 48.5\n"
                               "set_frequency bad\n",
                               "b.pcf", sink);
    REQUIRE(pcf.size() == 2);
    CHECK(pcf[0].net == "clk");
    CHECK(pcf[0].periodNs == 1000.0 / 12);
    CHECK(pcf[0].line == 2);
    CHECK(pcf[1].net == "u_pll.clk_o");
    CHECK(pcf[1].periodNs == 1000.0 / 48.5);
    CHECK(pcf[1].line == 3);
    auto d = sink.take();
    REQUIRE(d.size() == 1); // negative: set_frequency without a frequency
    CHECK(d[0].code == "CON-NEXTPNR-PARSE");
    CHECK(d[0].location.line == 4);

    const auto py = nextpnrScriptClocks("ctx.addClock(\"csi_rx_i.dphy_clk\", 96)\nctx.addClock('video_clk', 24)  # px\n"
                                        "# a comment\nctx.addClock(name, 12)\nprint(ctx)\n",
                                        "c.py", sink);
    REQUIRE(py.size() == 2);
    CHECK(py[0].net == "csi_rx_i.dphy_clk");
    CHECK(py[0].periodNs == 1000.0 / 96);
    CHECK(py[1].net == "video_clk");
    CHECK(py[1].periodNs == 1000.0 / 24);
    d = sink.take();
    // negative: a call with a variable is reported, other statements are counted
    REQUIRE(d.size() == 2);
    CHECK(d[0].code == "CON-NEXTPNR-PARSE");
    CHECK(d[0].location.line == 4);
    CHECK(d[1].code == "CON-NEXTPNR-IGNORED");
    CHECK(d[1].message.find("1 statement(s)") != std::string::npos);
}

TEST_CASE("nextpnr files: clocks on the physical nets", "[constraints][nextpnr]") {
    // the CSI-2 receiver's iCEBreaker test: ctx.addClock("uart_i.sys_clk_i", 12) names the board clock
    // inside the UART, ctx.addClock("video_clk", 24) the output of a divider
    test::TempDir dir;
    engine::ProjectConfig cfg;
    cfg.name = "ice";
    cfg.top = "top";
    cfg.sources = {dir.write("top.v", "module uart(input sys_clk_i, input d, output reg q); always @(posedge sys_clk_i) q <= d;"
                                      " endmodule\n"
                                      "module top(input clk12, input dphy_clk, input d, output q, output reg v, output reg w);\n"
                                      "  reg [1:0] div = 0; always @(posedge dphy_clk) div <= div + 1'b1;\n"
                                      "  wire video_clk = div[1];\n"
                                      "  always @(posedge video_clk) v <= d;\n"
                                      "  reg a; always @(posedge clk12) a <= d;\n"
                                      "  uart uart_i(.sys_clk_i(clk12), .d(a), .q(q));\n"
                                      "  always @(posedge dphy_clk) w <= v;\n"
                                      "endmodule\n")};
    cfg.sourceLibraries = {""};
    cfg.constraints = {dir.write("c.py", "ctx.addClock(\"dphy_clk\", 96)\nctx.addClock(\"video_clk\", 24)\n"
                                         "ctx.addClock(\"uart_i.sys_clk_i\", 12)\n"),
                       dir.write("p.pcf", "set_io clk12 35\nset_io dphy_clk 32\n")};
    auto r = run(cfg);
    REQUIRE(r->clocks);
    REQUIRE(r->cdc);
    // the UART's clock is the board clock: one clock for clk12 and the UART, no crossing between them
    const auto* uart = clockNamed(*r, "uart_i.sys_clk_i");
    REQUIRE(uart);
    CHECK(uart->registers() == 2);
    CHECK(clockNamed(*r, "clk12") == nullptr);
    // the divider's output stays derived from dphy_clk (related: no crossing to w)
    CHECK(clockNamed(*r, "video_clk") == nullptr);
    CHECK(count(*r, "CON-NEXTPNR-DERIVED") == 1);
    CHECK(r->cdc->stats.paths == 0);
    // set_io is placement: nothing to report
    CHECK(count(*r, "CON-UNKNOWN-COMMAND") == 0);
    // negative: a net that does not exist
    engine::ProjectConfig bad = cfg;
    bad.constraints = {dir.write("b.py", "ctx.addClock(\"no_such_net\", 50)\n")};
    auto b = run(bad);
    CHECK(count(*b, "CON-UNMATCHED") == 1);

    cfg.constraints = {dir.write("conditional.py",
        "ctx.addClock(\"dphy_clk\", 96)\nif False:\n    ctx.addClock(\"dphy_clk\", 3)\n")};
    const auto conditional = run(cfg);
    const auto* dphy = clockNamed(*conditional, "dphy_clk");
    REQUIRE(dphy);
    CHECK(dphy->periodNs == 1000.0 / 96);
    CHECK(count(*conditional, "CON-DUPLICATE-CLOCK") == 0);
    CHECK(count(*conditional, "CON-NEXTPNR-PARSE") == 1);
    const auto suggestion = engine::suggestConstraints(*conditional);
    CHECK(suggestion.groups == 0);
    CHECK(suggestion.text.find("review skipped clock constraints") != std::string::npos);
}

TEST_CASE("nextpnr targets bind literal scalar nets and reject ambiguous physical matches", "[constraints][nextpnr]") {
    test::TempDir dir;
    engine::ProjectConfig cfg;
    cfg.top = "top";
    cfg.sources = {dir.write("top.v", R"(
module child(input clk, d, output reg q);
    always @(posedge clk) q <= d;
endmodule
module top(input plain, dotted, special, nearby, punctuated, input [2:3] bus_clk, input d, output [6:0] q);
    wire \u.clk = dotted;
    wire \clk? = special;
    wire clkX = nearby;
    wire \clk{local = punctuated;
    child u(plain, d, q[0]);
    reg qd, qs, qn, qp, qb2, qb3;
    always @(posedge \u.clk ) qd <= d;
    always @(posedge \clk? ) qs <= qd;
    always @(posedge clkX) qn <= qs;
    always @(posedge \clk{local ) qp <= qn;
    always @(posedge bus_clk[2]) qb2 <= qp;
    always @(posedge bus_clk[3]) qb3 <= qb2;
    assign q[6:1] = {qb3, qb2, qp, qn, qs, qd};
endmodule
)")};
    cfg.sourceLibraries = {""};
    cfg.constraints = {
        dir.write("board.pcf", "set_frequency clk? 25\nset_frequency bus_clk[2] 50\n"),
        dir.write("clocks.py", "ctx.addClock(\"clk{local\", 20)\nctx.addClock(\"u.clk\", 33)\n"
                              "ctx.addClock(\"bus_clk\", 40)\nctx.addClock(\"cl?X\", 3)\n")
    };
    const auto result = run(cfg);
    REQUIRE(result->clocks);
    const auto* literal = clockNamed(*result, "clk?");
    REQUIRE(literal);
    CHECK(literal->sourceName == "top.special");
    CHECK(literal->periodNs == 40.0);
    const auto* indexed = clockNamed(*result, "bus_clk[2]");
    REQUIRE(indexed);
    CHECK(indexed->sourceName == "top.bus_clk[2]");
    CHECK(indexed->periodNs == 20.0);
    REQUIRE(clockNamed(*result, "bus_clk[3]"));
    CHECK_FALSE(clockNamed(*result, "bus_clk[3]")->periodNs);
    REQUIRE(clockNamed(*result, "nearby"));
    CHECK_FALSE(clockNamed(*result, "nearby")->periodNs);
    const auto* punctuated = clockNamed(*result, "clk{local");
    REQUIRE(punctuated);
    CHECK(punctuated->sourceName == "top.punctuated");
    CHECK(punctuated->periodNs == 50.0);
    CHECK(clockNamed(*result, "u.clk") == nullptr);
    CHECK(clockNamed(*result, "bus_clk") == nullptr);
    CHECK(count(*result, "CON-NEXTPNR-TARGET") == 2);
    CHECK(count(*result, "CON-UNMATCHED") == 1);
    CHECK(count(*result, "CON-PARSE") == 0);
    CHECK(engine::suggestConstraints(*result).groups == 0);
}

TEST_CASE("nextpnr scripts import standalone clock statements and preserve physical line numbers", "[constraints][nextpnr]") {
    using namespace constraints;
    const std::string script = R"py("""Description of the board.
ctx.addClock("doc", 5)
"""
# ctx.addClock("comment", 5)
ctx.addClock(
    "actual", # physical net
    48,
)
if False:
    ctx.addClock("disabled", 2)
if False: \
    ctx.addClock("inline", 2)
unverified = [
    ctx.addClock("nested", 2),
]
ctx.addClock("\\escaped", 12)
ctx.addClock("last", 24)
)py";
    CollectingDiagnosticSink sink;
    const auto clocks = nextpnrScriptClocks(script, "clocks.py", sink);
    REQUIRE(clocks.size() == 3);
    CHECK(clocks[0].net == "actual");
    CHECK(clocks[0].line == 5);
    CHECK(clocks[1].net == "\\escaped");
    CHECK(clocks[2].net == "last");
    CHECK(clocks[2].periodNs == 1000.0 / 24);
    const auto diagnostics = sink.take();
    REQUIRE(diagnostics.size() == 4);
    CHECK(diagnostics[0].code == "CON-NEXTPNR-PARSE");
    CHECK(diagnostics[0].location.line == 10);
    CHECK(diagnostics[1].code == "CON-NEXTPNR-PARSE");
    CHECK(diagnostics[1].location.line == 11);
    CHECK(diagnostics[2].code == "CON-NEXTPNR-PARSE");
    CHECK(diagnostics[2].location.line == 13);
    CHECK(diagnostics[3].code == "CON-NEXTPNR-IGNORED");
}

TEST_CASE("nextpnr files: frequency tokens must be finite positive decimal numbers", "[constraints][nextpnr]") {
    using namespace constraints;
    CollectingDiagnosticSink sink;
    const auto valid = pcfClocks("set_frequency clk 2.5e1\nset_frequency fast .5E+3\n", "valid.pcf", sink);
    REQUIRE(valid.size() == 2);
    CHECK(valid[0].periodNs == 40.0);
    CHECK(valid[1].periodNs == 2.0);
    CHECK(sink.take().empty());

    for (const auto* token : {"nan", "inf", "-inf", "1e9999", "1e-9999", "25MHz", "1,5", "0", "-2", "+25", "1e"}) {
        INFO(token);
        const auto invalid = pcfClocks(std::string("set_frequency clk ") + token + "\n", "bad.pcf", sink);
        CHECK(invalid.empty());
        const auto diagnostics = sink.take();
        REQUIRE(diagnostics.size() == 1);
        CHECK(diagnostics[0].code == "CON-NEXTPNR-PARSE");
        CHECK(diagnostics[0].location.line == 1);
    }
    // The Python reader uses the same parser for numeric literals.
    const auto py = nextpnrScriptClocks("ctx.addClock('clk', 2.5e1)\nctx.addClock('bad', 1e9999)\n", "c.py", sink);
    REQUIRE(py.size() == 1);
    CHECK(py[0].net == "clk");
    CHECK(py[0].periodNs == 40.0);
    const auto diagnostics = sink.take();
    REQUIRE(diagnostics.size() == 1);
    CHECK(diagnostics[0].location.line == 2);
}

TEST_CASE("nextpnr files: decimal clocks are independent of the process locale", "[constraints][nextpnr]") {
    struct CommaDecimal : std::numpunct<char> {
        char do_decimal_point() const override { return ','; }
    };
    struct RestoreLocale {
        std::locale previous = std::locale();
        ~RestoreLocale() { std::locale::global(previous); }
    };
    CollectingDiagnosticSink sink;
    std::vector<constraints::NextpnrClock> clocks;
    {
        RestoreLocale restore;
        std::locale::global(std::locale(std::locale::classic(), new CommaDecimal));
        clocks = constraints::pcfClocks("set_frequency clk 12.8\n", "clock.pcf", sink);
    }
    REQUIRE(clocks.size() == 1);
    CHECK(clocks[0].periodNs == 78.125);
    CHECK(sink.take().empty());
}
