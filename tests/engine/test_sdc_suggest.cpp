// Suggested constraints (stage 13): missing clocks, generated clocks for
// fabric dividers, and clock groups that preserve existing timing constraints.

#include "../TestUtil.h"
#include "clock/ClockModel.h"
#include "engine/AnalysisSession.h"
#include "engine/SdcSuggest.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

using namespace opencdc;

namespace {

std::shared_ptr<const engine::AnalysisResult> analyze(test::TempDir& dir, const std::string& hdl,
                                                      const std::vector<std::string>& sdcs,
                                                      engine::ConstraintDialect dialect = engine::ConstraintDialect::Auto,
                                                      bool gowinPrimitives = false,
                                                      std::string_view sourceFile = "t.v",
                                                      std::string_view constraintExtension = ".sdc") {
    engine::ProjectConfig cfg;
    cfg.name = "sug";
    cfg.top = "top";
    cfg.sources = {dir.write(std::string(sourceFile), hdl)};
    cfg.sourceLibraries = {""};
    if (sourceFile.ends_with(".sv"))
        cfg.language = frontend::LanguageStd::SystemVerilog2017;
    cfg.constraintDialect = dialect;
    cfg.options.gowinPrimitives = gowinPrimitives;
    for (std::size_t i = 0; i < sdcs.size(); ++i)
        cfg.constraints.push_back(dir.write("c" + std::to_string(i) + std::string(constraintExtension), sdcs[i]));
    engine::AnalysisSession session;
    NullProgressSink progress;
    CancellationToken cancel;
    auto r = session.run(cfg, progress, cancel);
    REQUIRE(r);
    for (const auto& d : r->diagnostics)
        UNSCOPED_INFO(format(d));
    return r;
}

std::size_t unknownPairs(const engine::AnalysisResult& r) {
    std::size_t n = 0;
    const auto& cm = *r.clocks;
    for (std::size_t i = 0; i < cm.clocks.size(); ++i)
        for (std::size_t j = i + 1; j < cm.clocks.size(); ++j)
            n += cm.relation(clock::ClockId{static_cast<std::uint32_t>(i)}, clock::ClockId{static_cast<std::uint32_t>(j)}) ==
                         clock::ClockRelation::Unknown
                     ? 1U
                     : 0U;
    return n;
}

constexpr const char* kDividers =
    "module sub(input clk, input d, output reg q); reg [3:0] cnt; always @(posedge clk) cnt <= cnt + 1'b1;\n"
    "  always @(posedge cnt[2]) q <= d; endmodule\n"
    "module top(input clk_a, input clk_b, input d, output reg q, output q2);\n"
    "  reg div = 1'b0; reg a;\n"
    "  always @(posedge clk_a) div <= ~div;\n"
    "  always @(posedge div) a <= d;\n"
    "  always @(posedge clk_b) q <= a;\n"
    "  sub u (.clk(clk_b), .d(a), .q(q2));\n"
    "endmodule\n";

} // namespace

TEST_CASE("Suggested constraints: input clocks, fabric dividers and groups", "[engine][sdc-suggest]") {
    test::TempDir dir;
    auto r = analyze(dir, kDividers, {});
    REQUIRE(r->clocks);
    REQUIRE(unknownPairs(*r) > 0);
    const auto sug = engine::suggestConstraints(*r);
    UNSCOPED_INFO(sug.text);
    CHECK(sug.clocks == 4);
    CHECK(sug.groups == 1);
    CHECK(sug.coveredPairs == sug.unknownPairCount);
    CHECK(sug.todos == 2);
    CHECK(sug.text.find("create_clock -name clk_a -period 10.000 [get_ports {clk_a}]") != std::string::npos);
    CHECK(sug.text.find("-source [get_pins {div_reg/C}] -divide_by 2 [get_pins {div_reg/Q}]") != std::string::npos);
    CHECK(sug.text.find("-source [get_pins {u/cnt_reg[2]/C}] -divide_by 8") != std::string::npos);
    CHECK(sug.text.find("set_clock_groups -asynchronous -group [get_clocks -include_generated_clocks {clk_a}] "
                        "-group [get_clocks -include_generated_clocks {clk_b}]") != std::string::npos);

    // read back: every clock is constrained and no relation is unknown
    auto again = analyze(dir, kDividers, {sug.text});
    REQUIRE(again->clocks);
    CHECK(unknownPairs(*again) == 0);
    CHECK(std::ranges::count_if(again->diagnostics, [](const Diagnostic& d) { return d.code.starts_with("CON-"); }) == 0);
    for (const auto& c : again->clocks->clocks) {
        INFO(c.name);
        CHECK((c.kind == clock::ClockKind::Constraint || c.kind == clock::ClockKind::Generated));
        CHECK(c.periodNs.has_value());
    }
    CHECK(engine::suggestConstraints(*again).clocks == 0); // nothing left to suggest
}

TEST_CASE("Generated clock suggestions use register behavior and normalized bit positions", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const std::string design = R"(
module top(input ca, cb, cc, d, en, output reg qdata, qtoggle, qcounter, qdown, qenable, qneg, qmodel, qb, qc);
    reg sampled, enabled_toggle, falling_toggle;
    reg [7:4] toggles, counter;
    reg [0:3] down;
    (* OPENCDC_CLOCK_RATIO = "3" *) reg modeled;
    always @(posedge ca) begin
        sampled <= d;
        toggles <= ~toggles;
        counter <= counter + 1'b1;
        down <= down - 1'b1;
        if (en) enabled_toggle <= ~enabled_toggle;
        modeled <= ~modeled;
    end
    always @(negedge ca) falling_toggle <= ~falling_toggle;
    always @(posedge sampled) qdata <= d;
    always @(posedge toggles[7]) qtoggle <= d;
    always @(posedge counter[7]) qcounter <= d;
    always @(posedge down[0]) qdown <= d;
    always @(posedge enabled_toggle) qenable <= d;
    always @(posedge falling_toggle) qneg <= d;
    always @(posedge modeled) qmodel <= d;
    always @(posedge cb) qb <= qcounter;
    always @(posedge cc) qc <= qb;
endmodule
)";
    const std::string constraints = R"(
create_clock -name A -period 10 [get_ports ca]
create_clock -name B -period 11 [get_ports cb]
create_clock -name C -period 12 [get_ports cc]
)";
    const auto original = analyze(dir, design, {constraints});
    const auto suggestion = engine::suggestConstraints(*original);
    UNSCOPED_INFO(suggestion.text);
    CHECK(suggestion.clocks == 4);
    for (const auto& pin : {"sampled", "enabled_toggle", "falling_toggle"}) {
        CHECK(suggestion.text.find(std::string("# VERIFY: ") + pin + " is driven by a register") != std::string::npos);
        CHECK(suggestion.text.find(std::string("create_generated_clock -name ") + pin) == std::string::npos);
    }
    CHECK(suggestion.groups == 1);
    CHECK(suggestion.text.find("-group [get_clocks -include_generated_clocks {B}] "
                               "-group [get_clocks -include_generated_clocks {C}]") != std::string::npos);
    CHECK(suggestion.text.find("-group [get_clocks -include_generated_clocks {A}]") == std::string::npos);
    const auto readback = analyze(dir, design, {constraints, suggestion.text});
    for (const auto& [name, expected] : std::vector<std::pair<std::string, double>>{
             {"toggles_7", 20.0}, {"counter_7", 160.0}, {"down_0", 160.0}, {"modeled", 30.0}}) {
        const auto id = readback->clocks->find(name);
        REQUIRE(id);
        CHECK(readback->clocks->clock(*id).periodNs == expected);
    }
    const auto unconstrained = analyze(dir, design, {});
    const auto withUnknownPeriod = engine::suggestConstraints(*unconstrained);
    CHECK(withUnknownPeriod.text.find("[get_pins {modeled_reg/C}] -divide_by 3") != std::string::npos);
}

TEST_CASE("Generated clock suggestions preserve known divider startup edges", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const std::string design = R"(
module top(input clk, d, output reg qzero, qone, qcounter, qdown, qrise, qunknown, qinverted);
    reg falling_zero = 1'b0, falling_one = 1'b1, uncertain;
    reg rising_one = 1'b1, inverted_toggle = 1'b0;
    reg [7:4] counter = 4'b0;
    reg [0:3] down = 4'd2;
    wire inverted_clk = ~clk;
    always @(negedge clk) begin
        falling_zero <= ~falling_zero;
        falling_one <= ~falling_one;
        counter <= counter + 1'b1;
        down <= down - 1'b1;
        uncertain <= ~uncertain;
    end
    always @(posedge clk) rising_one <= ~rising_one;
    always @(posedge inverted_clk) inverted_toggle <= ~inverted_toggle;
    always @(posedge falling_zero) qzero <= d;
    always @(posedge falling_one) qone <= d;
    always @(posedge counter[7]) qcounter <= d;
    always @(posedge down[0]) qdown <= d;
    always @(posedge rising_one) qrise <= d;
    always @(posedge uncertain) qunknown <= d;
    always @(posedge inverted_toggle) qinverted <= d;
endmodule
)";
    std::string constraints;
    double rise = 0;
    double fall = 5;
    SECTION("explicit master waveform") {
        constraints = "create_clock -name master -period 10 -waveform {2 8} [get_ports clk]\n";
        rise = 2;
        fall = 8;
    }
    SECTION("default waveform from a declared master") {
        constraints = "create_clock -name master -period 10 [get_ports clk]\n";
    }
    struct Expected {
        const char* clock;
        const char* edges;
        double period;
        std::vector<double> waveform;
    };
    const std::vector<Expected> expected{
        {"falling_zero", "{2 4 6}", 20, {fall, fall + 10}},
        {"falling_one", "{4 6 8}", 20, {fall + 10, fall + 20}},
        {"counter_7", "{16 32 48}", 160, {fall + 70, fall + 150}},
        {"down_0", "{6 22 38}", 160, {fall + 20, fall + 100}},
        {"rising_one", "{3 5 7}", 20, {rise + 10, rise + 20}},
        {"inverted_toggle", "{2 4 6}", 20, {fall, fall + 10}},
    };
    for (const auto dialect : {engine::ConstraintDialect::Auto, engine::ConstraintDialect::Quartus}) {
        const auto original = analyze(dir, design, {constraints}, dialect);
        const auto suggestion = engine::suggestConstraints(*original);
        UNSCOPED_INFO(suggestion.text);
        CHECK(suggestion.clocks == expected.size());
        CHECK(suggestion.text.find("# VERIFY: uncertain is driven by a register") != std::string::npos);
        CHECK(suggestion.text.find("create_generated_clock -name uncertain") == std::string::npos);
        CHECK(suggestion.text.find("-name inverted_toggle -source [get_ports {clk}] -edges {2 4 6}") != std::string::npos);
        const auto readback = analyze(dir, design, {constraints, suggestion.text}, dialect);
        for (const auto& [name, edges, period, waveform] : expected) {
            CHECK(suggestion.text.find(std::string(" -edges ") + edges) != std::string::npos);
            const auto id = readback->clocks->find(name);
            REQUIRE(id);
            CHECK(readback->clocks->clock(*id).periodNs == period);
            CHECK(readback->clocks->clock(*id).waveform == waveform);
        }
    }
}

TEST_CASE("Wrapping counter suggestions preserve exact startup edges and duty cycle", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const std::string design = R"(
module top(input clk, d, enable, input [3:0] reload_data, output reg [17:0] q);
    reg [1:0] mod3 = 0, uncertain, illegal = 3, load_one = 0, controlled = 0;
    reg [3:0] mod10 = 0, mod11 = 0, mod6 = 2, mod12 = 0, mod4 = 0;
    reg [3:0] reload_up = 3, reload_down = 9, reload_multiple = 9;
    reg [3:0] nonzero_multi = 2, variable_reload = 3, inverted_range = 3;
    reg child = 0, reload_child = 0;
    wire terminal_down = reload_down == 4'd4;
    always @(posedge clk) begin
        mod3 <= mod3 == 2 ? 0 : mod3 + 1'b1;
        mod11 <= mod11 == 4'd10 ? 0 : mod11 + 1'b1;
        mod6 <= mod6 != 4'd5 ? 1'b1 + mod6 : 0;
        mod12 <= mod12 == 4'd11 ? 0 : mod12 + 1'b1;
        mod4 <= mod4 == 4'd3 ? 0 : mod4 + 1'b1;
        uncertain <= uncertain == 2'd2 ? 0 : uncertain + 1'b1;
        illegal <= illegal == 2'd2 ? 0 : illegal + 1'b1;
        load_one <= load_one == 2'd2 ? 1 : load_one + 1'b1;
        reload_up <= reload_up == 4'd7 ? 4'd2 : reload_up + 1'b1;
        reload_down <= terminal_down ? 4'd9 : reload_down - 1'b1;
        reload_multiple <= reload_multiple != 4'd2 ? reload_multiple - 1'b1 : 4'd9;
        nonzero_multi <= nonzero_multi == 4'd11 ? 4'd2 : nonzero_multi + 1'b1;
        variable_reload <= variable_reload == 4'd7 ? reload_data : variable_reload + 1'b1;
        inverted_range <= inverted_range == 4'd2 ? 4'd7 : inverted_range + 1'b1;
        if (enable)
            controlled <= controlled == 2'd2 ? 0 : controlled + 1'b1;
    end
    always @(negedge clk) mod10 <= mod10 == 4'd9 ? 0 : mod10 + 1'b1;
    always @(negedge mod6[1]) child <= ~child;
    always @(negedge reload_up[1]) reload_child <= ~reload_child;
    always @(posedge mod3[1]) q[0] <= d;
    always @(posedge mod10[3]) q[1] <= d;
    always @(posedge mod11[1]) q[2] <= d;
    always @(posedge mod6[1]) q[3] <= d;
    always @(posedge mod12[1]) q[4] <= d;
    always @(posedge mod4[2]) q[5] <= d;
    always @(posedge uncertain[1]) q[6] <= d;
    always @(posedge illegal[1]) q[7] <= d;
    always @(posedge load_one[1]) q[8] <= d;
    always @(posedge controlled[1]) q[9] <= d;
    always @(posedge child) q[10] <= d;
    always @(posedge reload_up[1]) q[11] <= d;
    always @(posedge reload_down[2]) q[12] <= d;
    always @(posedge reload_multiple[1]) q[13] <= d;
    always @(posedge nonzero_multi[1]) q[14] <= d;
    always @(posedge variable_reload[1]) q[15] <= d;
    always @(posedge inverted_range[1]) q[16] <= d;
    always @(posedge reload_child) q[17] <= d;
endmodule
)";
    struct Expected {
        const char* name;
        const char* edges;
        double period;
        std::vector<double> waveform;
    };
    const std::vector<Expected> expected{
        {"mod3_1", "{3 5 9}", 30, {12, 22}},
        {"mod10_3", "{16 20 36}", 100, {78, 98}},
        {"mod6_1", "{11 15 23}", 60, {52, 72}},
        {"mod12_1", "{3 7 11}", 40, {12, 32}},
        {"child", "{2 4 6}", 120, {12, 72}},
        {"reload_up_1", "{5 13 17}", 60, {22, 62}},
        {"reload_down_2", "{3 11 15}", 60, {12, 52}},
        {"reload_multiple_1", "{3 7 11}", 40, {12, 32}},
        {"reload_child", "{2 4 6}", 120, {2, 62}},
    };
    for (const auto dialect : {engine::ConstraintDialect::Auto, engine::ConstraintDialect::Quartus}) {
        const std::string constraints = dialect == engine::ConstraintDialect::Quartus
            ? "set_time_format -unit ps\ncreate_clock -name master -period 10000 -waveform {2000 8000} [get_ports clk]\n"
            : "create_clock -name master -period 10 -waveform {2 8} [get_ports clk]\n";
        const auto result = analyze(dir, design, {constraints}, dialect);
        const auto suggestion = engine::suggestConstraints(*result);
        UNSCOPED_INFO(suggestion.text);
        CHECK(suggestion.clocks == expected.size());
        for (const std::string name : {"mod11[1]", "mod4[2]", "uncertain[1]", "illegal[1]", "load_one[1]", "controlled[1]",
                                       "nonzero_multi[1]", "variable_reload[1]", "inverted_range[1]"})
            CHECK(suggestion.text.find("# VERIFY: " + name + " is driven by a register") != std::string::npos);
        const auto readback = analyze(dir, design, {constraints, suggestion.text}, dialect);
        for (const auto& [name, edges, period, waveform] : expected) {
            const auto start = suggestion.text.find(std::string("create_generated_clock -name ") + name + ' ');
            REQUIRE(start != std::string::npos);
            CHECK(suggestion.text.substr(start, suggestion.text.find('\n', start) - start).find(
                      std::string(" -edges ") + edges) != std::string::npos);
            const auto id = readback->clocks->find(name);
            REQUIRE(id);
            CHECK(readback->clocks->clock(*id).periodNs == period);
            CHECK(readback->clocks->clock(*id).waveform == waveform);
        }
    }
    const auto withoutMasterWaveform = analyze(dir, design, {});
    const auto suggestion = engine::suggestConstraints(*withoutMasterWaveform);
    CHECK(suggestion.clocks == 1);
    CHECK(suggestion.text.find("create_generated_clock") == std::string::npos);
}

TEST_CASE("Cascaded divider suggestions retain startup edges in master order", "[engine][sdc-suggest]") {
    test::TempDir dir;
    std::string design = R"(
module top(input clk, d, output reg qa, qb, qc, qd, qe);
    reg first = 1'b1, second = 1'b1, falling = 1'b0, inverted = 1'b0, third = 1'b0;
    wire inv = ~first;
    always @(posedge third) qd <= d;
    always @(posedge clk) first <= ~first;
    always @(posedge first) second <= ~second;
    always @(negedge first) falling <= ~falling;
    always @(posedge inv) inverted <= ~inverted;
    always @(posedge second) third <= ~third;
    always @(posedge second) qa <= d;
    always @(posedge falling) qb <= d;
    always @(posedge inverted) qc <= d;
    always @(posedge first) qe <= d;
endmodule
)";

    SECTION("Exact edges use the exported master and its initial level") {
        bool startsHigh = true;
        SECTION("initially low master") {
            startsHigh = false;
            design.replace(design.find("first = 1'b1"), std::string_view("first = 1'b1").size(), "first = 1'b0");
        }
        SECTION("initially high master") {}
        for (const auto dialect : {engine::ConstraintDialect::Auto, engine::ConstraintDialect::Quartus}) {
            const std::string constraints = dialect == engine::ConstraintDialect::Quartus
                ? "set_time_format -unit ps\ncreate_clock -name master -period 10000 [get_ports clk]\n"
                : "create_clock -name master -period 10 [get_ports clk]\n";
            const auto original = analyze(dir, design, {constraints}, dialect);
            REQUIRE(original->clocks);
            REQUIRE(original->clocks->find("top.first"));
            REQUIRE(original->clocks->find("top.third"));
            CHECK(original->clocks->find("top.third")->index() < original->clocks->find("top.first")->index());
            const auto suggestion = engine::suggestConstraints(*original);
            UNSCOPED_INFO(suggestion.text);
            REQUIRE(suggestion.clocks == 5);
            const auto first = suggestion.text.find("create_generated_clock -name first ");
            const auto second = suggestion.text.find("create_generated_clock -name second ");
            const auto third = suggestion.text.find("create_generated_clock -name third ");
            REQUIRE(third != std::string::npos);
            CHECK(first < second);
            CHECK(second < third);
            CHECK(suggestion.text.find("-name inverted -source [get_pins {first_reg/Q}] -edges {2 4 6}") !=
                  std::string::npos);
            const auto shift = dialect == engine::ConstraintDialect::Quartus
                ? " -edge_shift {-20ns -20ns -20ns}" : " -edge_shift {-20 -20 -20}";
            CHECK((suggestion.text.find(shift) != std::string::npos) == startsHigh);

            const auto readback = analyze(dir, design, {constraints, suggestion.text}, dialect);
            REQUIRE(readback->clocks);
            CHECK(std::ranges::none_of(readback->diagnostics, [](const auto& d) { return d.code.starts_with("CON-"); }));
            const auto phase = startsHigh ? 10.0 : 0.0;
            const auto fallingPhase = startsHigh ? 0.0 : 10.0;
            const auto check = [&](const char* name, const char* master, double period, std::vector<double> waveform) {
                const auto id = readback->clocks->find(name);
                const auto masterId = readback->clocks->find(master);
                REQUIRE(id);
                REQUIRE(masterId);
                CHECK(readback->clocks->clock(*id).master == *masterId);
                CHECK(readback->clocks->verifiedPeriod(*id) == period);
                CHECK(readback->clocks->clock(*id).waveform == waveform);
            };
            check("first", "master", 20, {phase, phase + 10});
            check("second", "first", 40, {phase + 20, phase + 40});
            check("third", "second", 80, {phase + 20, phase + 60});
            check("falling", "first", 40, {fallingPhase, fallingPhase + 20});
            check("inverted", "first", 40, {fallingPhase, fallingPhase + 20});
        }
    }

    SECTION("Ratio-only suggestions do not supply startup edges") {
        design.replace(design.find("first = 1'b1"), std::string_view("first = 1'b1").size(), "first");
        const auto original = analyze(dir, design, {"create_clock -name master -period 10 [get_ports clk]\n"});
        const auto suggestion = engine::suggestConstraints(*original);
        CHECK(suggestion.clocks == 3);
        CHECK(suggestion.text.find(" -edges ") == std::string::npos);
        CHECK(suggestion.text.find("create_generated_clock -name falling") == std::string::npos);
        CHECK(suggestion.text.find("create_generated_clock -name inverted") == std::string::npos);
    }

    SECTION("A suggested base clock precedes its generated clocks") {
        const auto original = analyze(dir, design, {});
        const auto suggestion = engine::suggestConstraints(*original);
        const auto base = suggestion.text.find("create_clock -name clk ");
        const auto first = suggestion.text.find("create_generated_clock -name first ");
        REQUIRE(first != std::string::npos);
        CHECK(base < first);
        CHECK(suggestion.todos == 1);
        CHECK(suggestion.text.find(" -edges ") == std::string::npos);
    }

    SECTION("A withheld master holds its dependent suggestions") {
        const auto original = analyze(dir, design, {R"(
create_clock -name master -period 10 [get_ports clk]
set_clock_groups -physically_exclusive -group master -group first
)"});
        const auto suggestion = engine::suggestConstraints(*original);
        CHECK(suggestion.withheldClockNames == 1);
        CHECK(suggestion.clocks == 0);
        CHECK(suggestion.text.find("confirm the upstream divider first before declaring second") != std::string::npos);
        CHECK(suggestion.text.find("confirm the upstream divider second before declaring third") != std::string::npos);
    }
}

TEST_CASE("A verified opaque clock period alone cannot locate divider startup edges", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const std::string design = R"(
module top(input d, output reg sampled);
    wire src;
    reg divided = 1'b0;
    OSC #(.FREQ_DIV(7)) osc_i (.OSCOUT(src));
    always @(negedge src) divided <= ~divided;
    always @(posedge divided) sampled <= d;
endmodule
)";
    const auto result = analyze(dir, design, {}, engine::ConstraintDialect::Auto, true);
    REQUIRE(result->clocks);
    const auto oscillator = result->clocks->find("top.osc_i.OSCOUT");
    REQUIRE(oscillator);
    CHECK(result->clocks->verifiedPeriod(*oscillator).has_value());
    CHECK(result->clocks->clock(*oscillator).waveform.empty());
    const auto suggestion = engine::suggestConstraints(*result);
    CHECK(suggestion.text.find("create_clock -name osc_i_OSCOUT") != std::string::npos);
    CHECK(suggestion.text.find("create_generated_clock -name divided") == std::string::npos);
    CHECK(suggestion.text.find("# VERIFY: divided is driven by a register") != std::string::npos);
}

TEST_CASE("Inverted divider suggestions select only the declared master source bit", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const std::string design = R"(
module leaf(input clk, d, output reg q);
    reg upstream = 1'b0, downstream = 1'b0;
    wire inv = ~upstream;
    always @(posedge clk) upstream <= ~upstream;
    always @(posedge inv) downstream <= ~downstream;
    always @(posedge downstream) q <= d;
endmodule
module top(input clk, d, output q);
    if (1) begin : g
        leaf u(clk, d, q);
    end
endmodule
)";
    const std::string constraints = R"(
create_clock -name master -period 10 -waveform {2 8} [get_ports clk]
create_generated_clock -name upstream -source [get_ports clk] -edges {1 3 5} [get_pins g.u/upstream_reg/Q]
)";
    for (const auto dialect : {engine::ConstraintDialect::Auto, engine::ConstraintDialect::Quartus}) {
        const auto original = analyze(dir, design, {constraints}, dialect);
        const auto suggestion = engine::suggestConstraints(*original);
        UNSCOPED_INFO(suggestion.text);
        REQUIRE(suggestion.clocks == 1);
        CHECK(suggestion.text.find("-source [get_pins {g.u/upstream_reg/Q}] -edges {2 4 6} "
                                   "[get_pins {g.u/downstream_reg/Q}]") != std::string::npos);
        const auto readback = analyze(dir, design, {constraints, suggestion.text}, dialect);
        const auto id = readback->clocks->find("g_u_downstream");
        REQUIRE(id);
        CHECK(readback->clocks->clock(*id).periodNs == 40);
        CHECK(readback->clocks->clock(*id).waveform == std::vector<double>{12, 32});
    }
    const auto ambiguous = analyze(dir, design, {constraints +
        "create_generated_clock -name second -add -source [get_ports clk] -edges {1 5 9} "
        "[get_pins g.u/upstream_reg/Q]\n"});
    const auto suggestion = engine::suggestConstraints(*ambiguous);
    CHECK(suggestion.clocks == 0);
    CHECK(suggestion.text.find("# VERIFY: g.u.downstream is driven by a register") != std::string::npos);
}

TEST_CASE("Suggested constraints: GT clock pins and vendor-derived clocks", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const std::string v =
        "module top(input refclk, input rxp, input rxn, input clk_a, input d, input [31:0] w, output reg q,\n"
        "           output reg [31:0] rx);\n"
        "  wire rxoutclk, c0; wire [63:0] rxdata;\n"
        "  GTXE2_CHANNEL ch (.GTREFCLK0(refclk), .GTXRXP(rxp), .GTXRXN(rxn), .RXOUTCLK(rxoutclk),\n"
        "    .RXUSRCLK2(rxoutclk), .RXDATA(rxdata));\n"
        "  MMCME2_BASE #(.CLKFBOUT_MULT_F(10.0), .CLKOUT0_DIVIDE_F(5.0)) m (.CLKIN1(clk_a), .CLKOUT0(c0),\n"
        "    .RST(1'b0), .PWRDWN(1'b0));\n"
        "  reg a; always @(posedge c0) a <= d;\n"
        "  always @(posedge rxoutclk) begin q <= a; rx <= rxdata[31:0]; end\n"
        "endmodule\n";
    auto r = analyze(dir, v, {"create_clock -name clk_a -period 10 [get_ports clk_a]\n"});
    REQUIRE(r->clocks);
    const auto sug = engine::suggestConstraints(*r);
    UNSCOPED_INFO(sug.text);
    CHECK(sug.text.find("create_clock -name ch_RXOUTCLK -period 10.000 [get_pins {ch/RXOUTCLK}]") != std::string::npos);
    CHECK(sug.text.find("# derived automatically by the vendor tool: m.CLKOUT0 = 5.000 ns (clk_a x 0.5)") !=
          std::string::npos);
    CHECK(sug.text.find("# already constrained: clk_a (10.000 ns)") != std::string::npos);
    CHECK(sug.text.find("-group [get_clocks -include_generated_clocks {clk_a}]") != std::string::npos);
    auto again = analyze(dir, v, {"create_clock -name clk_a -period 10 [get_ports clk_a]\n", sug.text});
    REQUIRE(again->clocks);
    CHECK(unknownPairs(*again) == 0);
}

TEST_CASE("Suggested clock targets preserve a generate scope within an instance name", "[engine][sdc-suggest]") {
    const std::string design = R"(
module divider(input a, d, output reg sampled);
    reg tone = 0;
    always @(posedge a) tone <= ~tone;
    always @(posedge tone) sampled <= d;
endmodule
module top(input a, refclk, rxp, rxn, d, output reg q, output sampled);
    wire rxclk;
    reg launch;
    generate if (1) begin : bank
        GTXE2_CHANNEL ch (.GTREFCLK0(refclk), .GTXRXP(rxp), .GTXRXN(rxn),
                          .RXOUTCLK(rxclk), .RXUSRCLK2(rxclk));
        divider sub(a, d, sampled);
    end endgenerate
    always @(posedge a) launch <= d;
    always @(posedge rxclk) q <= launch;
endmodule
)";
    const std::string original = "create_clock -name A -period 10 [get_ports a]\nset_input_delay -clock A 0 [get_ports d]\n";
    test::TempDir dir;
    const auto before = analyze(dir, design, {original});
    REQUIRE(before->clocks);
    const auto suggestion = engine::suggestConstraints(*before);
    CHECK(suggestion.clocks == 2);
    CHECK(suggestion.text.find("[get_pins {bank.ch/RXOUTCLK}]") != std::string::npos);
    CHECK(suggestion.text.find("[get_pins {bank.sub/tone_reg/C}] -divide_by 2 [get_pins {bank.sub/tone_reg/Q}]") !=
          std::string::npos);

    const auto after = analyze(dir, design, {original, suggestion.text});
    REQUIRE(after->clocks);
    const auto rx = after->clocks->find("bank_ch_RXOUTCLK");
    const auto divided = after->clocks->find("bank_sub_tone");
    REQUIRE(rx);
    REQUIRE(divided);
    CHECK(after->clocks->clock(*rx).sourceName == "top.bank.ch.RXOUTCLK");
    CHECK(after->clocks->clock(*divided).sourceName == "top.bank.sub.tone");
    CHECK(after->clocks->clock(*divided).periodNs == 20);
    CHECK(std::ranges::none_of(after->diagnostics, [](const Diagnostic& d) { return d.code == "CON-UNMATCHED"; }));
}

TEST_CASE("A clock pin without a portable selector stays outside executable suggestions", "[engine][sdc-suggest]") {
    const std::string design = R"(
module top(input a, refclk, rxp, rxn, d, output reg q);
    wire rxclk;
    reg launch, divided = 0;
    GTXE2_CHANNEL \bank/clock (.GTREFCLK0(refclk), .GTXRXP(rxp), .GTXRXN(rxn),
                              .RXOUTCLK(rxclk), .RXUSRCLK2(rxclk));
    always @(posedge a) launch <= d;
    always @(posedge rxclk) divided <= ~divided;
    always @(posedge divided) q <= launch;
endmodule
)";
    const std::string original = "create_clock -name A -period 10 [get_ports a]\nset_input_delay -clock A 0 [get_ports d]\n";
    test::TempDir dir;
    const auto before = analyze(dir, design, {original});
    REQUIRE(before->clocks);
    REQUIRE(before->clocks->clocks.size() == 3);
    const auto suggestion = engine::suggestConstraints(*before);
    CHECK(suggestion.clocks == 0);
    CHECK(suggestion.groups == 0);
    CHECK(suggestion.withheldClockTargets == 1);
    CHECK(suggestion.text.find("confirm a unique pin or net for the clock") != std::string::npos);
    CHECK(suggestion.text.find("before declaring divided") != std::string::npos);
    CHECK(suggestion.text.find("create_generated_clock") == std::string::npos);
}

TEST_CASE("A divider needs an available master through vendor clock buffers", "[engine][sdc-suggest]") {
    test::TempDir dir;
    std::string design = R"(
module top(input [1:0] a, input b, d, output reg q, distinct);
    reg first = 0, second = 0, sampled = 0;
    always @(posedge second) sampled <= d;
    always @(posedge a[1]) first <= ~first;
    always @(posedge first) second <= ~second;
    always @(posedge b) q <= sampled;
    always @(posedge a[0]) distinct <= d;
endmodule
)";
    bool buffered = false;
    SECTION("direct root") {}
    SECTION("automatically derived BUFR clock") {
        buffered = true;
        design.insert(design.find("    reg first"), R"(
    wire buffered_clock;
    BUFR #(.BUFR_DIVIDE("2"), .SIM_DEVICE("7SERIES")) clock_buffer (
        .I(a[1]), .O(buffered_clock), .CE(1'b1), .CLR(1'b0));
)");
        design.replace(design.find("posedge a[1]"), std::string_view("posedge a[1]").size(), "posedge buffered_clock");
    }
    const std::string constraints = "create_clock -name B -period 12 [get_ports b]\n";
    const std::string group = "set_clock_groups -physically_exclusive -group B -group a_1\n";

    const auto withheld = analyze(dir, design, {constraints, group});
    const auto suggestion = engine::suggestConstraints(*withheld);
    UNSCOPED_INFO(suggestion.text);
    CHECK(suggestion.withheldClockNames == 1);
    CHECK(suggestion.clocks == 1);
    CHECK(suggestion.text.find("create_clock -name a_0 ") != std::string::npos);
    CHECK(suggestion.text.find("create_generated_clock") == std::string::npos);
    if (buffered) {
        CHECK(suggestion.text.find("confirm the upstream clock a[1] before declaring clock_buffer") != std::string::npos);
        CHECK(suggestion.text.find("before declaring first") != std::string::npos);
    }
    else {
        CHECK(suggestion.text.find("confirm the upstream clock a[1] before declaring first") != std::string::npos);
    }
    CHECK(suggestion.text.find("confirm the upstream divider first before declaring second") != std::string::npos);
    const auto readback = analyze(dir, design, {constraints, group, suggestion.text});
    REQUIRE(readback->clocks);
    CHECK(readback->clocks->find("top.second"));
    CHECK_FALSE(readback->clocks->find("second"));

    const auto allowed = analyze(dir, design, {constraints});
    const auto exportable = engine::suggestConstraints(*allowed);
    const auto root = exportable.text.find("create_clock -name a_1 ");
    const auto first = exportable.text.find("create_generated_clock -name first ");
    const auto second = exportable.text.find("create_generated_clock -name second ");
    REQUIRE(second != std::string::npos);
    CHECK(root < first);
    CHECK(first < second);
    const auto applied = analyze(dir, design, {constraints, exportable.text});
    REQUIRE(applied->clocks);
    const auto id = applied->clocks->find("second");
    REQUIRE(id);
    CHECK(applied->clocks->verifiedPeriod(*id) == (buffered ? 80 : 40));
}

TEST_CASE("Suggested base clock periods survive readback with time units and full precision", "[engine][sdc-suggest]") {
    const std::string design = R"(
module top(input a, b, d, output reg qb, qosc);
    wire osc;
    reg launch;
    OSC #(.FREQ_DIV(7), .DEVICE("GW1N-1")) osc_i (.OSCOUT(osc));
    always @(posedge a) launch <= d;
    always @(posedge b) qb <= launch;
    always @(posedge osc) qosc <= launch;
endmodule
)";
    bool explicitNs = false;
    std::string original;
    SECTION("default nanoseconds") {
        original = "create_clock -name A -period 20 [get_ports a]\n";
    }
    SECTION("Quartus input with a picosecond default") {
        original = "set_time_format -unit ps\ncreate_clock -name A -period 20000 [get_ports a]\n";
        explicitNs = true;
    }
    original += "set_input_delay -clock A 0 [get_ports d]\n";
    test::TempDir dir;
    const auto before = analyze(dir, design, {original}, engine::ConstraintDialect::Auto, true);
    REQUIRE(before->clocks);
    const auto oscillator = before->clocks->find("top.osc_i.OSCOUT");
    REQUIRE(oscillator);
    const auto period = before->clocks->verifiedPeriod(*oscillator);
    REQUIRE(period);
    CHECK(*period > 29);
    CHECK(*period < 30);

    const auto suggestion = engine::suggestConstraints(*before);
    CHECK(suggestion.clocks == 2);
    CHECK(suggestion.todos == 1);
    CHECK(suggestion.text.find("# VERIFY: modeled period and waveform of osc_i.OSCOUT") != std::string::npos);
    CHECK(suggestion.text.find(explicitNs ? "-period 10.000ns [get_ports {b}]" : "-period 10.000 [get_ports {b}]") !=
          std::string::npos);
    if (explicitNs)
        CHECK(suggestion.text.find("ns [get_pins {osc_i/OSCOUT}]") != std::string::npos);

    const auto after = analyze(dir, design, {original, suggestion.text}, engine::ConstraintDialect::Auto, true);
    REQUIRE(after->clocks);
    const auto output = after->clocks->find("osc_i_OSCOUT");
    const auto input = after->clocks->find("b");
    REQUIRE(output);
    REQUIRE(input);
    CHECK(after->clocks->verifiedPeriod(*output) == period);
    CHECK(after->clocks->verifiedPeriod(*input) == 10.0);
}

TEST_CASE("Suggested constraints negative: a fully constrained design needs nothing", "[engine][sdc-suggest]") {
    test::TempDir dir;
    auto r = analyze(dir,
                     "module top(input clk_a, input clk_b, input d, output reg q);\n"
                     "  reg a; always @(posedge clk_a) a <= d; always @(posedge clk_b) q <= a;\n"
                     "endmodule\n",
                     {"create_clock -name clk_a -period 10 [get_ports clk_a]\n"
                      "create_clock -name clk_b -period 7 [get_ports clk_b]\n"
                      "set_clock_groups -asynchronous -group clk_a -group clk_b\n"});
    const auto sug = engine::suggestConstraints(*r);
    CHECK(sug.clocks == 0);
    CHECK(sug.groups == 0);
    CHECK(sug.unknownPairCount == 0);
    CHECK(sug.text.find("no clock groups needed") != std::string::npos);
}

TEST_CASE("Skipped clock groups defer asynchronous suggestions", "[engine][sdc-suggest]") {
    const std::string design = R"(
module top(input a, b, c, d, output reg qb, qc);
    reg source;
    always @(posedge a) source <= d;
    always @(posedge b) qb <= source;
    always @(posedge c) qc <= source;
endmodule
)";
    const std::string clocks = R"(
create_clock -name A -period 10 [get_ports a]
create_clock -name B -period 12 [get_ports b]
create_clock -name C -period 14 [get_ports c]
set_input_delay -clock A 0 [get_ports d]
)";
    const std::string group = "set_clock_groups -physically_exclusive -group A";
    const std::string review = "review skipped set_clock_groups declarations";

    struct RejectedGroup {
        std::string command;
        std::string code;
    };
    const RejectedGroup rejected[] = {
        {group + "\n -group B\n", "CON-CLOCK-GROUP-CONTINUATION"},
        {group + " -group B -allow_paths -quiet\n", "CON-UNSUPPORTED-OPTION"},
        {group + " -group B -unknown\n", "CON-CLOCK-GROUP-ARGS"},
        {group + " -asynchronous -group B\n", "CON-PARSE"},
        {group + " -group {A B}\n", "CON-GROUP-OVERLAP"},
        {group + " -group [get_clocks -filter {VENDOR_UNKNOWN == 1} B]\n", "CON-TCL-DEFERRED-OPERAND"},
        {group + " -group [get_clocks -filter {PERIOD > Inf} B]\n", "CON-PARSE"},
        {group + " -group [get_clocks -regexp {[(}]\n", "CON-PARSE"},
        {group + " -group [get_clocks -of_objects [get_ports b] B]\n", "CON-PARSE"},
        {group + " -group [get_clocks -bad_option B]\n", "CON-TCL-DEFERRED-OPERAND"},
        {"set bad [get_clocks -filter {VENDOR_UNKNOWN == 1} B]\n" + group + " -group $bad\n",
         "CON-TCL-DEFERRED-OPERAND"},
    };
    for (const auto& entry : rejected) {
        CAPTURE(entry.code);
        test::TempDir dir;
        const auto analysis = analyze(dir, design, {clocks, entry.command});
        REQUIRE(analysis->cdc);
        CHECK(analysis->cdc->paths.size() == 2);
        CHECK(std::ranges::any_of(analysis->diagnostics, [&](const Diagnostic& diag) { return diag.code == entry.code; }));
        const auto suggestion = engine::suggestConstraints(*analysis);
        CHECK(suggestion.unknownPairCount == 3);
        CHECK(suggestion.coveredPairs == 0);
        CHECK(suggestion.groups == 0);
        CHECK(suggestion.text.find("\nset_clock_groups ") == std::string::npos);
        CHECK(suggestion.text.find(review) != std::string::npos);
    }

    {
        test::TempDir dir;
        const auto analysis = analyze(dir, design, {clocks, group + " -group [get_clocks -filter {NAME == missing} B]\n"});
        REQUIRE(analysis->constraints);
        CHECK_FALSE(analysis->constraints->hasSkippedClockGroups);
        CHECK(engine::suggestConstraints(*analysis).text.find(review) == std::string::npos);
    }

    for (const bool queryFailed : {true, false}) {
        CAPTURE(queryFailed);
        test::TempDir dir;
        const std::string predicate = queryFailed ? "VENDOR_UNKNOWN == 1" : "NAME == missing";
        const auto fallback = "set selected [get_clocks -filter {" + predicate + "} B]\n" +
            "if {[llength $selected] == 0} { " + group + " -group B }\n";
        const auto analysis = analyze(dir, design, {clocks, fallback});
        REQUIRE(analysis->cdc);
        CHECK(analysis->cdc->paths.size() == (queryFailed ? 2 : 1));
        CHECK(std::ranges::any_of(analysis->diagnostics, [](const Diagnostic& diag) {
            return diag.code == "CON-TCL-DEFERRED-CONDITION";
        }) == queryFailed);
        if (queryFailed)
            CHECK(engine::suggestConstraints(*analysis).groups == 0);
    }

    test::TempDir dir;
    const auto valid = analyze(dir, design, {clocks, group + " \\\n -group B\n"});
    REQUIRE(valid->cdc);
    CHECK(valid->cdc->paths.size() == 1);
    const auto suggestion = engine::suggestConstraints(*valid);
    CHECK(suggestion.unknownPairCount == 2);
    CHECK(suggestion.coveredPairs == 2);
    CHECK(suggestion.groups == 2);
    CHECK(suggestion.text.find(review) == std::string::npos);
}

TEST_CASE("Failed physical object queries cannot activate Tcl clock constraints", "[engine][sdc-suggest]") {
    const std::string design = R"(
module top(input a, b, c, d, output reg qb, qc);
    reg launch;
    always @(posedge a) launch <= d;
    always @(posedge b) qb <= launch;
    always @(posedge c) qc <= launch;
endmodule
)";
    const std::string clocks = R"(
create_clock -name A -period 10 [get_ports a]
create_clock -name B -period 12 [get_ports b]
set_input_delay -clock A 0 [get_ports d]
)";
    struct Case {
        std::string selector;
        engine::ConstraintDialect dialect = engine::ConstraintDialect::Auto;
        bool rejected = true;
    };
    for (const auto& [selector, dialect, rejected] : std::vector<Case>{
             {"get_ports -filter {VENDOR_UNKNOWN == 1} b"},
             {"get_pins -filter {VENDOR_UNKNOWN == 1} qb_reg/C"},
             {"get_pins -regexp -filter {VENDOR_UNKNOWN == 1} {qb_reg/C}"},
             {"get_nets -filter {VENDOR_UNKNOWN == 1} b"},
             {"get_cells -filter {VENDOR_UNKNOWN == 1} qb_reg"},
             {"get_pins -of_objects [get_cells qb_reg] -filter {VENDOR_UNKNOWN == 1}"},
             {"get_pins -regexp {qb_reg/C}", engine::ConstraintDialect::Quartus},
             {"get_registers -bad_option", engine::ConstraintDialect::Quartus},
             {"all_inputs -bad_option"},
             {"get_ports -quiet -filter {NAME == missing} b", engine::ConstraintDialect::Auto, false},
         }) {
        CAPTURE(selector);
        test::TempDir dir;
        const std::string fallback = "set selected [get_clocks -of_objects [" + selector + "]]\n"
            "if {[llength $selected] == 0} { set_clock_groups -physically_exclusive -group A -group B }\n";
        const auto analysis = analyze(dir, design, {clocks, fallback}, dialect);
        REQUIRE(analysis->cdc);
        CHECK(analysis->cdc->paths.size() == (rejected ? 2 : 1));
        CHECK(std::ranges::any_of(analysis->diagnostics, [](const Diagnostic& diag) {
            return diag.code == "CON-TCL-DEFERRED-CONDITION";
        }) == rejected);
        const auto suggestion = engine::suggestConstraints(*analysis);
        CHECK(suggestion.text.find("create_clock -name c ") != std::string::npos);
        if (rejected) {
            CHECK(suggestion.groups == 0);
            CHECK(suggestion.text.find("review skipped clock constraints") != std::string::npos);
        }
    }

    for (const bool includeUnsupportedPort : {true, false}) {
        CAPTURE(includeUnsupportedPort);
        test::TempDir dir;
        const std::string sources = includeUnsupportedPort
            ? "set sources [concat [get_cells qb_reg] [get_ports b]]\n"
            : "set sources [get_cells qb_reg]\n";
        const auto analysis = analyze(dir, design, {clocks, sources +
            "set_false_path -from [get_clocks A] -to [get_pins -of_objects $sources -filter {NAME =~ */D}]\n"});
        REQUIRE(analysis->constraints);
        CHECK(analysis->constraints->pathExceptions.size() == (includeUnsupportedPort ? 0 : 1));
        CHECK(std::ranges::any_of(analysis->diagnostics, [](const Diagnostic& diag) {
            return diag.code == "CON-TCL-DEFERRED-OPERAND";
        }) == includeUnsupportedPort);
    }
}

TEST_CASE("Mixed physical lists preserve Tcl members without becoming partial timing collections", "[engine][sdc-suggest]") {
    const std::string design = R"(
module top(input a, b, c, d, output reg qb, qc);
    reg launch;
    always @(posedge a) launch <= d;
    always @(posedge b) qb <= launch;
    always @(posedge c) qc <= launch;
endmodule
)";
    const std::string clocks = R"(
create_clock -name A -period 10 [get_ports a]
create_clock -name B -period 12 [get_ports b]
set_input_delay -clock A 0 [get_ports d]
)";
    const std::string cut = "set_clock_groups -physically_exclusive -group A -group B";
    for (const std::string setup : {
             "set members [concat [get_ports b] {{two words}}]\n",
             "set members [list [get_ports b] {two words}]\n",
             "set members [get_ports b]\nlappend members {two words}\n",
         }) {
        CAPTURE(setup);
        test::TempDir dir;
        const std::string check = R"(
set seen 0
foreach item $members {incr seen}
if {[llength $members] == 2 && $seen == 2 && [lindex $members end] eq {two words} &&
    [get_object_info -name [lindex $members 0]] eq "b"} {
)" + cut + "}\n";
        const auto analysis = analyze(dir, design, {clocks, setup, check});
        REQUIRE(analysis->constraints);
        CHECK(analysis->constraints->groups.size() == 1);
        CHECK(std::ranges::none_of(analysis->diagnostics, [](const Diagnostic& diagnostic) {
            return constraints::isUnresolvedTclConstraint(diagnostic);
        }));
        REQUIRE(analysis->cdc);
        CHECK(analysis->cdc->paths.size() == 1);
    }

    for (const std::string command : {
             "create_clock -name replacement -period 40 [concat [get_ports a] b]",
             "create_generated_clock -name derived -source [concat [get_ports a] b] [get_ports c]",
             "create_generated_clock -name derived -source [get_ports a] [concat [get_ports c] b]",
             "set_input_delay -clock A 1 [list [get_ports d] c]",
             "set_false_path -from [get_clocks A] -to [get_pins -of_objects [concat [get_cells qb_reg] b]]",
             "if {[get_collection_size [concat [get_ports b] c]] == 1} {"
             "set_clock_groups -physically_exclusive -group A -group B}",
             "if {[get_collection_size [get_clocks -of_objects [list [get_ports b] [get_clocks A]]]] == 1} {"
             "set_clock_groups -physically_exclusive -group A -group B}",
         }) {
        CAPTURE(command);
        test::TempDir dir;
        const auto analysis = analyze(dir, design, {clocks, command});
        REQUIRE(analysis->constraints);
        CHECK(analysis->constraints->groups.empty());
        CHECK(analysis->constraints->pathExceptions.empty());
        CHECK(analysis->constraints->clocks.size() == 2);
        CHECK(analysis->constraints->inputDelays.size() == 1);
        CHECK(std::ranges::any_of(analysis->diagnostics, [](const Diagnostic& diagnostic) {
            return diagnostic.code == constraints::kTclClockCollectionCode;
        }));
        REQUIRE(analysis->cdc);
        CHECK(analysis->cdc->paths.size() == 2);
        CHECK(engine::suggestConstraints(*analysis).groups == 0);
    }
}

TEST_CASE("Suggested clock names preserve existing named clock groups on readback", "[engine][sdc-suggest]") {
    const std::string design = R"(
module top(input a, input [1:0] b, input d, output reg qb, qc);
    reg source;
    always @(posedge a) source <= d;
    always @(posedge b[0]) qb <= source;
    always @(posedge b[1]) qc <= source;
endmodule
)";
    const std::string definitions = R"(
create_clock -name A -period 10 [get_ports a]
set_input_delay -clock A 0 [get_ports d]
set_clock_groups -physically_exclusive -group A -group )";
    struct Selector {
        std::string expression;
        std::size_t withheld;
        std::size_t paths;
    };
    const Selector cases[] = {
        {"b_0", 1, 2},
        {"b_*", 2, 2},
        {"{b[0]}", 1, 1},
        {"{b[0] b_0}", 0, 1},
        {"b*", 0, 0},
    };
    for (const auto& entry : cases) {
        CAPTURE(entry.expression);
        const std::string original = definitions + entry.expression + '\n';
        test::TempDir dir;
        const auto before = analyze(dir, design, {original});
        REQUIRE(before->cdc);
        CHECK(before->cdc->paths.size() == entry.paths);
        const auto suggestion = engine::suggestConstraints(*before);
        CHECK(suggestion.withheldClockNames == entry.withheld);
        CHECK(suggestion.clocks == 2 - entry.withheld);
        if (entry.withheld != 0) {
            CHECK(suggestion.groups == 0);
            CHECK(suggestion.text.find("would change existing clock group membership") != std::string::npos);
        }
        const auto after = analyze(dir, design, {original, suggestion.text});
        REQUIRE(after->cdc);
        CHECK(after->cdc->paths.size() == entry.paths);
    }
}

TEST_CASE("A proposed divider name cannot activate an existing exclusive group", "[engine][sdc-suggest]") {
    const std::string design = R"(
module divider(input a, d, output reg q);
    reg toggle = 0;
    always @(posedge a) toggle <= ~toggle;
    always @(posedge toggle) q <= d;
endmodule
module top(input a, b, d, output reg q);
    wire launch;
    divider u(a, d, launch);
    always @(posedge b) q <= launch;
endmodule
)";
    const std::string original = R"(
create_clock -name A -period 10 [get_ports a]
create_clock -name B -period 12 [get_ports b]
set_input_delay -clock A 0 [get_ports d]
set_clock_groups -physically_exclusive -group B -group u_toggle
)";
    test::TempDir dir;
    const auto before = analyze(dir, design, {original});
    REQUIRE(before->cdc);
    REQUIRE(before->cdc->paths.size() == 1);
    const auto suggestion = engine::suggestConstraints(*before);
    CHECK(suggestion.withheldClockNames == 1);
    CHECK(suggestion.clocks == 0);
    CHECK(suggestion.text.find("declaring 'u_toggle' would change existing clock group membership") != std::string::npos);
    CHECK(suggestion.text.find("\ncreate_generated_clock ") == std::string::npos);
    const auto after = analyze(dir, design, {original, suggestion.text});
    REQUIRE(after->cdc);
    CHECK(after->cdc->paths.size() == 1);
}

TEST_CASE("Suggested clock declarations preserve I/O delay references on readback", "[engine][sdc-suggest]") {
    const std::string design = R"(
module top(input a, input [1:0] b, input d, e, output reg q, qb, qc, output o);
    reg launch;
    always @(posedge a) begin launch <= d; q <= e; end
    always @(posedge b[0]) qb <= launch;
    always @(posedge b[1]) qc <= launch;
    assign o = launch;
endmodule
)";
    const std::string common = R"(
create_clock -name A -period 10 [get_ports a]
set_input_delay -clock A 0 [get_ports d]
)";
    struct DelayCase {
        std::string command;
        std::size_t paths;
        std::size_t outputs;
    };
    const DelayCase cases[] = {
        {"set_input_delay -clock {b[0]} 0 [get_ports e]", 3, 0},
        {"set_output_delay -clock {b[0]} 1 [get_ports o]", 2, 1},
        {"set_output_delay -clock b_0 1 [get_ports o]", 2, 0},
        {"set_output_delay -clock [get_clocks {b[0]}] 1 [get_ports o]", 2, 1},
        {R"(set_output_delay -clock [get_clocks -regexp {{^b\[0\]$}}] 1 [get_ports o])", 2, 1},
    };
    for (const auto& entry : cases) {
        CAPTURE(entry.command);
        const std::string original = common + entry.command + '\n';
        test::TempDir dir;
        const auto before = analyze(dir, design, {original});
        REQUIRE(before->cdc);
        CHECK(before->cdc->paths.size() == entry.paths);
        CHECK(before->cdc->outputs.size() == entry.outputs);
        const auto suggestion = engine::suggestConstraints(*before);
        CHECK(suggestion.withheldClockNames == 1);
        CHECK(suggestion.groups == 0);
        CHECK(suggestion.text.find("declaring 'b_0' would change an existing I/O delay clock reference") != std::string::npos);
        CHECK(suggestion.text.find("\ncreate_clock -name b_1 ") != std::string::npos);
        const auto after = analyze(dir, design, {original, suggestion.text});
        REQUIRE(after->cdc);
        CHECK(after->cdc->paths.size() == entry.paths);
        CHECK(after->cdc->outputs.size() == entry.outputs);
    }
}

TEST_CASE("Suggested input clocks preserve existing generated clock master references", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const std::string design = R"(
module top(input [1:0] a, input b, d, output reg qa, qb, qc);
    reg first = 0, launch = 0;
    always @(posedge a[1]) begin
        first <= ~first;
        launch <= d;
    end
    always @(posedge first) qa <= launch;
    always @(posedge b) qb <= qa;
    always @(posedge a[0]) qc <= d;
endmodule
)";
    struct Example {
        const char* selector;
        const char* before;
        const char* after;
        bool withheld;
        bool declared;
    };
    for (const auto& [selector, before, after, withheld, declared] : std::vector<Example>{
             {"a_1", "", "", true, false},
             {"a_1*", "", "", true, false},
             {"{a[1]}", "a[1]", "a[1]", true, false},
             {"[get_clocks -of_objects [get_ports {a[1]}]]", "a[1]", "a_1", false, false},
             {"[get_clocks A]", "A", "A", false, true},
         }) {
        CAPTURE(selector);
        std::string constraints = "create_clock -name B -period 12 [get_ports b]\n";
        if (declared)
            constraints += "create_clock -name A -period 11 [get_ports {a[1]}]\n";
        constraints += "create_generated_clock -name first_existing -source [get_ports {a[1]}] -master_clock " +
                       std::string(selector) + " -divide_by 2 [get_pins first_reg/Q]\n";
        const auto original = analyze(dir, design, {constraints});
        const auto master = [](const auto& result) -> const clock::Clock* {
            REQUIRE(result.clocks);
            const auto id = result.clocks->find("first_existing");
            REQUIRE(id);
            const auto input = result.clocks->clock(*id).master;
            return input.valid() ? &result.clocks->clock(input) : nullptr;
        };
        const auto* originalMaster = master(*original);
        CHECK((originalMaster ? originalMaster->name : "") == before);
        const auto suggestion = engine::suggestConstraints(*original);
        UNSCOPED_INFO(suggestion.text);
        CHECK(suggestion.withheldClockNames == (withheld ? 1 : 0));
        CHECK(suggestion.text.find("create_clock -name a_0 ") != std::string::npos);
        CHECK((suggestion.text.find("create_clock -name a_1 ") != std::string::npos) == (!withheld && !declared));
        CHECK((suggestion.text.find("an existing generated clock master selection") != std::string::npos) == withheld);

        const auto readback = analyze(dir, design, {constraints, suggestion.text});
        const auto* readbackMaster = master(*readback);
        CHECK((readbackMaster ? readbackMaster->name : "") == after);
        if (originalMaster && readbackMaster)
            CHECK(readbackMaster->source == originalMaster->source);
        REQUIRE(original->cdc);
        REQUIRE(readback->cdc);
        CHECK(readback->cdc->paths.size() == original->cdc->paths.size());
        if (!*before) {
            CHECK(original->cdc->paths.size() == 2);
            CHECK(std::ranges::all_of(readback->cdc->paths, [](const auto& path) {
                return path.relation == clock::ClockRelation::Unknown;
            }));
        }
    }
}

TEST_CASE("Suggested fabric dividers preserve existing generated clock master names", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const std::string design = R"(
module top(input a, d, output reg q);
    reg pre = 0, divided = 0;
    always @(posedge a) pre <= ~pre;
    always @(posedge pre) divided <= ~divided;
    always @(posedge divided) q <= d;
endmodule
)";
    const std::string constraints = R"(
create_clock -name A -period 10 [get_ports a]
create_generated_clock -name G -source [get_nets pre] -master_clock top.pre -divide_by 2 [get_pins divided_reg/Q]
)";
    const auto original = analyze(dir, design, {constraints});
    const auto suggestion = engine::suggestConstraints(*original);
    CHECK(suggestion.withheldClockNames == 1);
    CHECK(suggestion.clocks == 0);
    CHECK(suggestion.text.find("declaring 'pre' would change an existing generated clock master selection") !=
          std::string::npos);
    const auto readback = analyze(dir, design, {constraints, suggestion.text});
    REQUIRE(readback->clocks);
    const auto root = readback->clocks->find("top.pre");
    const auto derived = readback->clocks->find("G");
    REQUIRE(root);
    REQUIRE(derived);
    CHECK(readback->clocks->clock(*derived).master == *root);
}

TEST_CASE("An appended clock of the same name can change earlier timing selectors", "[engine][sdc-suggest]") {
    const std::string design = R"(
module top(input a, b, d, output reg sample, output o);
    reg launch;
    always @(posedge a) launch <= d;
    always @(posedge b) sample <= launch;
    assign o = launch;
endmodule
)";
    const std::string common = R"(
create_clock -name A -period 10 [get_ports a]
set_input_delay -clock A 0 [get_ports d]
)";
    const auto compare = [&](const std::string& command, std::string_view withheldReason, bool output) {
        test::TempDir dir;
        const std::string original = common + command + '\n';
        const auto before = analyze(dir, design, {original});
        REQUIRE(before->cdc);
        REQUIRE(before->cdc->paths.size() == 1);
        CHECK(before->cdc->outputs.size() == (output ? 1 : 0));
        const auto suggestion = engine::suggestConstraints(*before);
        CHECK(suggestion.withheldClockNames == (withheldReason.empty() ? 0 : 1));
        if (withheldReason.empty())
            CHECK(suggestion.text.find("\ncreate_clock -name b ") != std::string::npos);
        else
            CHECK(suggestion.text.find(withheldReason) != std::string::npos);
        const auto after = analyze(dir, design, {original, suggestion.text});
        REQUIRE(after->cdc);
        REQUIRE(after->cdc->paths.size() == 1);
        CHECK(after->cdc->outputs.size() == (output ? 1 : 0));
        if (!withheldReason.empty())
            CHECK(after->cdc->paths.front().relation == before->cdc->paths.front().relation);
    };
    compare("set_output_delay -clock [get_clocks b] 1 [get_ports o]", "an existing I/O delay clock reference", true);
    compare("set_output_delay -clock b 1 [get_ports o]", "", true);
    compare("set_output_delay -clock [get_clocks -of_objects [get_ports b]] 1 [get_ports o]", "", true);
    compare("set_false_path -from [get_clocks A] -to [get_clocks b]", "an existing timing exception clock selection", false);
    compare("set_max_delay -datapath_only -from [get_clocks A] -to [get_clocks b] 1",
            "an existing timing exception clock selection", false);
}

TEST_CASE("Clock group suggestions preserve existing timing between clock families", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const std::string design = R"(
module top(input ca, cb, cc, d, output reg qb, qc, output qout);
    reg div = 0, a;
    always @(posedge ca) div <= ~div;
    always @(posedge div) a <= d;
    always @(posedge cb) qb <= a;
    always @(posedge cc) qc <= a;
    assign qout = a;
endmodule
)";
    std::string constraints = R"(
create_clock -name A -period 10 [get_ports ca]
create_clock -name B -period 11 [get_ports cb]
create_clock -name C -period 12 [get_ports cc]
create_generated_clock -name A_div -divide_by 2 -source [get_ports ca] [get_nets div]
set_input_delay -clock A_div 0 [get_ports d]
set_output_delay -clock B 1 [get_ports qout]
)";
    bool knownDirection = false;
    bool unmodeled = false;
    SECTION("a directional clock-level limit") {
        constraints += "set_max_delay -datapath_only -from [get_clocks A_div] -to [get_clocks B] 6\n";
        knownDirection = true;
    }
    SECTION("a limit on a register path") {
        constraints += "set_max_delay -datapath_only -from [get_cells a_reg] -to [get_cells qb_reg] 6\n";
    }
    SECTION("a limit to a timed output port") {
        constraints += "set_max_delay -datapath_only -from [get_clocks A_div] -to [get_ports qout] 6\n";
    }
    SECTION("a limit on a timed input port") {
        constraints += "set_max_delay -datapath_only -from [get_ports d] -to [get_cells qb_reg] 6\n";
    }
    SECTION("an unmodeled delay") {
        constraints += "set_min_delay -from [get_clocks A_div] -to [get_clocks B] 1\n";
        unmodeled = true;
    }

    using clock::ClockRelation;
    const auto relation = [](const auto& result, const char* from, const char* to) {
        const auto source = result.clocks->find(from);
        const auto destination = result.clocks->find(to);
        REQUIRE(source);
        REQUIRE(destination);
        return result.clocks->relation(*source, *destination);
    };
    const auto original = analyze(dir, design, {constraints});
    const auto sug = engine::suggestConstraints(*original);
    UNSCOPED_INFO(sug.text);
    CHECK(sug.unknownPairCount == 5);
    CHECK(sug.coveredPairs == (unmodeled ? 0 : 3));
    CHECK(sug.groups == (unmodeled ? 0 : 2));
    CHECK(sug.text.find(unmodeled ? "review the unmodeled min/max delays" : "2 clock pair(s) with unresolved") !=
          std::string::npos);
    CHECK(relation(*original, "A_div", "B") == (knownDirection ? ClockRelation::Asynchronous : ClockRelation::Unknown));

    const auto reapplied = analyze(dir, design, {constraints, sug.text});
    CHECK(relation(*reapplied, "B", "A_div") == ClockRelation::Unknown);
    CHECK(relation(*reapplied, "A_div", "B") == relation(*original, "A_div", "B"));
    CHECK(relation(*reapplied, "A", "A_div") == ClockRelation::Synchronous);
    CHECK(relation(*reapplied, "A", "B") == ClockRelation::Unknown);
    const auto proposed = unmodeled ? ClockRelation::Unknown : ClockRelation::Asynchronous;
    CHECK(relation(*reapplied, "C", "A_div") == proposed);
    CHECK(relation(*reapplied, "A_div", "C") == proposed);
    CHECK(relation(*reapplied, "B", "C") == proposed);
    CHECK(relation(*reapplied, "C", "B") == proposed);
}

TEST_CASE("Suggested periods preserve unresolved delay expressions on readback", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const std::string design = R"(
module top(input a, b, c, d, output reg q, third);
    reg launch;
    always @(posedge a) launch <= d;
    always @(posedge b) q <= launch;
    always @(posedge c) third <= d;
endmodule
)";
    std::string setup = R"(
create_clock -name A -period 12 [get_ports a]
set_input_delay -clock A 0 [get_ports d]
)";
    std::string formula = "[get_property PERIOD [get_clocks -of_objects [get_ports b]]]";
    bool known = false;
    bool requiresC = false;
    SECTION("one missing physical period") {}
    SECTION("multiple missing operands in a Tcl function") {
        requiresC = true;
        formula = "max(" + formula + ", [get_property PERIOD [get_clocks -of_objects [get_ports c]]])";
    }
    SECTION("the user has already timed the physical reference") {
        known = true;
        setup += "create_clock -name B -period 14 [get_ports b]\n";
    }
    const auto limits =
        "set_max_delay -datapath_only -from [get_clocks A] -to [get_cells q_reg] [expr {0.5 * " + formula + "}]\n" +
        "set_max_delay -from [get_clocks A] -to [get_clocks -of_objects [get_ports b]] [expr {2 + " + formula + "}]\n" +
        "set_min_delay -from [get_clocks A] -to [get_clocks -of_objects [get_ports b]] [expr {" + formula + "}]\n";
    const auto analyzeXdc = [&](const std::vector<std::string>& files) {
        return analyze(dir, design, files, engine::ConstraintDialect::Auto, false, "t.v", ".xdc");
    };
    const auto original = analyzeXdc({setup, limits});
    REQUIRE(original->clocks);
    const auto suggestion = engine::suggestConstraints(*original);
    UNSCOPED_INFO(suggestion.text);
    CHECK(suggestion.withheldClockPeriods == (known ? 0 : requiresC ? 2 : 1));
    CHECK(suggestion.text.find("create_clock -name b ") == std::string::npos);
    CHECK((suggestion.text.find("create_clock -name c ") != std::string::npos) == !requiresC);
    CHECK((suggestion.text.find("would supply a period used by an existing timing expression") != std::string::npos) ==
          !known);

    const auto readback = analyzeXdc({setup, limits, suggestion.text});
    REQUIRE(readback->clocks);
    REQUIRE(readback->clocks->maxDelayLimits.size() == 2);
    REQUIRE(readback->clocks->minDelayLimits.size() == 1);
    if (known) {
        CHECK(readback->clocks->maxDelayLimits[0].value == 7.0);
        CHECK(readback->clocks->maxDelayLimits[1].value == 16.0);
        CHECK(readback->clocks->minDelayLimits[0].value == 14.0);
    }
    else {
        CHECK_FALSE(readback->clocks->maxDelayLimits[0].value);
        CHECK_FALSE(readback->clocks->maxDelayLimits[1].value);
        CHECK_FALSE(readback->clocks->minDelayLimits[0].value);
        REQUIRE(readback->cdc);
        CHECK(std::ranges::any_of(readback->cdc->paths, [](const auto& path) {
            return path.relation == clock::ClockRelation::Unknown;
        }));
        CHECK(std::ranges::any_of(readback->diagnostics, [](const auto& d) {
            return d.code == "CON-TIMING-UNRESOLVED-LIMIT";
        }));
    }
}

TEST_CASE("Suggested declarations protect the clock selections of Vivado min and max delays", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const std::string design = R"(
module top(input a, input [1:0] b, input d, output reg q, r);
    always @(posedge b[1]) q <= d;
    always @(posedge b[0]) r <= d;
endmodule
)";
    const std::string sdc = R"(
create_clock -name A -period 12 [get_ports a]
set_max_delay -from [get_clocks A] -to [get_clocks {b[1]}] 5
set_min_delay -from [get_clocks A] -to [get_clocks {b[1]}] 1
)";
    const auto original = analyze(dir, design, {sdc}, engine::ConstraintDialect::Auto, false, "t.v", ".xdc");
    REQUIRE(original->clocks);
    const auto suggestion = engine::suggestConstraints(*original);
    CHECK(suggestion.withheldClockNames == 1);
    CHECK(suggestion.clocks == 1);
    CHECK(suggestion.text.find("declaring 'b_1' would change an existing min/max delay clock selection") !=
          std::string::npos);
    CHECK(suggestion.text.find("create_clock -name b_0 ") != std::string::npos);
    const auto readback = analyze(dir, design, {sdc, suggestion.text}, engine::ConstraintDialect::Auto, false, "t.v", ".xdc");
    REQUIRE(readback->clocks);
    const auto master = readback->clocks->find("b[1]");
    REQUIRE(master);
    CHECK(readback->clocks->clock(*master).kind == clock::ClockKind::Primary);
    REQUIRE(readback->clocks->maxDelayLimits.size() == 1);
    REQUIRE(readback->clocks->minDelayLimits.size() == 1);
    CHECK(readback->clocks->maxDelayLimits.front().value == 5.0);
    CHECK(readback->clocks->minDelayLimits.front().value == 1.0);
}

TEST_CASE("Proposed periods preserve clock filter membership", "[engine][sdc-suggest]") {
    test::TempDir dir;
    std::string design = R"(
module top(input a,b,c,d, output reg q,other);
    reg launch;
    always @(posedge a) launch <= d;
    always @(posedge b) q <= launch;
    always @(posedge c) other <= d;
endmodule
)";
    std::string constraints = R"(
create_clock -name A -period 12 [get_ports a]
set_input_delay -clock A 0 [get_ports d]
)";
    std::string queried = "[get_ports b]";
    std::string predicate = "period < 12";
    bool dependsOnPeriod = true;
    SECTION("the filtered clock has no period") {}
    SECTION("a generated clock has an unverified master period") {
        design.replace(design.find("    reg launch;"), std::string_view("    reg launch;").size(),
                       "    reg launch, divided = 0;\n    always @(posedge b) divided <= ~divided;");
        design.replace(design.find("@(posedge b) q"), std::string_view("@(posedge b) q").size(),
                       "@(posedge divided) q");
        constraints += "create_generated_clock -name D -source [get_ports b] -divide_by 2 [get_pins divided_reg/Q]\n";
        queried = "[get_nets divided]";
        predicate = "PERIOD < 25";
    }
    SECTION("a known name already determines the Boolean expression") {
        predicate = "NAME == b || PERIOD < 12";
        dependsOnPeriod = false;
    }
    constraints += "set_clock_groups -asynchronous -group A -group [get_clocks -of_objects " + queried +
                   " -filter {" + predicate + "}]\n";
    const auto original = analyze(dir, design, {constraints});
    const auto suggestion = engine::suggestConstraints(*original);
    UNSCOPED_INFO(suggestion.text);
    CHECK(suggestion.withheldClockPeriods == (dependsOnPeriod ? 1 : 0));
    CHECK((suggestion.text.find("would supply a period used by an existing clock filter") != std::string::npos) ==
          dependsOnPeriod);
    CHECK((suggestion.text.find("create_clock -name b ") != std::string::npos) == !dependsOnPeriod);
    CHECK(suggestion.text.find("create_clock -name c ") != std::string::npos);
    const auto readback = analyze(dir, design, {constraints, suggestion.text});
    REQUIRE(readback->cdc);
    REQUIRE(readback->cdc->paths.size() == 2);
    if (dependsOnPeriod) {
        CHECK(std::ranges::all_of(readback->cdc->paths, [](const auto& path) {
            return path.relation == clock::ClockRelation::Unknown;
        }));
        CHECK(std::ranges::any_of(readback->diagnostics, [](const auto& d) { return d.code == "CON-GROUP-UNRESOLVED"; }));
    }
}

TEST_CASE("Suggested declarations preserve clock filters that inspect names and kinds", "[engine][sdc-suggest]") {
    test::TempDir dir;
    std::string design = R"(
module top(input a, input [1:0] b, input c,d, output reg q,other);
    reg launch, divided = 0;
    always @(posedge a) launch <= d;
    always @(posedge b[1]) divided <= ~divided;
    always @(posedge divided) q <= launch;
    always @(posedge c) other <= d;
endmodule
)";
    std::string constraints = R"(
create_clock -name A -period 12 [get_ports a]
set_input_delay -clock A 0 [get_ports d]
)";
    std::string queried = "[get_nets divided]";
    std::string predicate, withheld;
    bool permitsBaseSuggestion = false;
    bool expansion = false;
    SECTION("a sanitized input name would add a member") {
        design.replace(design.find("@(posedge divided) q"), std::string_view("@(posedge divided) q").size(),
                       "@(posedge b[1]) q");
        queried = "[get_ports {b[1]}]";
        predicate = "name == b_1";
        withheld = "b_1";
    }
    SECTION("a sanitized input name would remove a member") {
        design.replace(design.find("@(posedge divided) q"), std::string_view("@(posedge divided) q").size(),
                       "@(posedge b[1]) q");
        queried = "[get_ports {b[1]}]";
        predicate = "NAME == {b[1]}";
        withheld = "b_1";
    }
    SECTION("an inferred divider would become user generated") {
        constraints += "create_clock -name B -period 14 [get_ports {b[1]}]\n";
        predicate = "IS_USER_GENERATED";
        withheld = "divided";
    }
    SECTION("the proposed name of the existing master would remove a member") {
        predicate = "MASTER_CLOCK == {b[1]}";
        withheld = "b_1";
    }
    SECTION("the subject and master suggestions would add a member together") {
        predicate = "NAME == divided && MASTER_CLOCK == b_1";
        withheld = "divided";
        permitsBaseSuggestion = true;
    }
    SECTION("a proposed divider would enter a retained generated clock expansion") {
        constraints += "create_clock -name B -period 14 [get_ports {b[1]}]\n";
        queried = "[get_ports {b[1]}]";
        withheld = "divided";
        expansion = true;
        SECTION("the expansion includes a filter on generated kind") {
            predicate = "IS_GENERATED";
        }
        SECTION("the expansion has no filter") {}
    }
    constraints += "set_clock_groups -asynchronous -group A -group [get_clocks ";
    if (expansion)
        constraints += "-include_generated_clocks ";
    constraints += "-of_objects " + queried;
    if (!predicate.empty())
        constraints += " -filter {" + predicate + "}";
    constraints += "]\n";
    const auto original = analyze(dir, design, {constraints});
    const auto suggestion = engine::suggestConstraints(*original);
    UNSCOPED_INFO(suggestion.text);
    CHECK(suggestion.withheldClockNames == 1);
    CHECK(suggestion.groups == 0);
    const auto affected = expansion ? "generated clock expansion" : "clock filter result";
    CHECK(suggestion.text.find("declaring '" + withheld + "' would change an existing " + affected) !=
          std::string::npos);
    CHECK(suggestion.text.find("create_clock -name c ") != std::string::npos);
    CHECK((suggestion.text.find("create_clock -name b_1 ") != std::string::npos) == permitsBaseSuggestion);
    const auto readback = analyze(dir, design, {constraints, suggestion.text});
    REQUIRE(original->cdc);
    REQUIRE(readback->cdc);
    REQUIRE(original->cdc->paths.size() == 2);
    REQUIRE(readback->cdc->paths.size() == 2);
    for (std::size_t i = 0; i < original->cdc->paths.size(); ++i)
        CHECK(readback->cdc->paths[i].relation == original->cdc->paths[i].relation);
}

TEST_CASE("A proposed capture period cannot resolve a delay through a register clock", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const std::string design = R"(
module top(input a, b, d, output reg q);
    reg launch, divided = 0;
    always @(posedge a) launch <= d;
    always @(posedge b) divided <= ~divided;
    always @(posedge divided) q <= launch;
endmodule
)";
    std::string clockDeclaration;
    SECTION("generated clock master") {
        clockDeclaration = "create_generated_clock -name B_div -source [get_ports b] -divide_by 2 [get_pins divided_reg/Q]\n";
    }
    SECTION("capture period bound of a declared register clock") {
        clockDeclaration = "create_clock -name B_div -period 20 [get_pins divided_reg/Q]\n";
    }
    const auto constraints = "create_clock -name A -period 12 [get_ports a]\n" + clockDeclaration +
        "set_max_delay -datapath_only -from [get_clocks A] -to [get_cells q_reg] [get_property PERIOD [get_clocks B_div]]\n";
    const auto original = analyze(dir, design, {constraints});
    REQUIRE(original->clocks);
    REQUIRE(original->clocks->maxDelayLimits.size() == 1);
    CHECK_FALSE(original->clocks->maxDelayLimits.front().value);
    const auto suggestion = engine::suggestConstraints(*original);
    CHECK(suggestion.withheldClockPeriods == 1);
    CHECK(suggestion.clocks == 0);
    CHECK(suggestion.text.find("declaring 'b' would supply a period used by an existing timing expression") !=
          std::string::npos);
    const auto readback = analyze(dir, design, {constraints, suggestion.text});
    REQUIRE(readback->clocks);
    REQUIRE(readback->clocks->maxDelayLimits.size() == 1);
    CHECK_FALSE(readback->clocks->maxDelayLimits.front().value);
}

TEST_CASE("Suggested periods preserve Tcl timing reads of vendor clocks", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const std::string design = R"(
module top(input a,b,c,d, output reg q, other);
    wire pll_out, feedback;
    MMCME2_BASE #(.CLKIN1_PERIOD(8.0), .CLKFBOUT_MULT_F(8.0), .CLKOUT0_DIVIDE_F(4.0), .DIVCLK_DIVIDE(1))
        m(.CLKIN1(b), .CLKFBIN(feedback), .CLKFBOUT(feedback), .CLKOUT0(pll_out), .PWRDWN(1'b0), .RST(1'b0));
    reg launch;
    always @(posedge a) launch <= d;
    always @(posedge pll_out) q <= launch;
    always @(posedge c) other <= d;
endmodule
)";
    std::string constraints = R"(
create_clock -name A -period 12 [get_ports a]
set_input_delay -clock A 0 [get_ports d]
)";
    bool inputAlreadyDeclared = false;
    SECTION("the configured master period is used by the read") {}
    SECTION("the input clock is already declared with its actual period") {
        constraints += "create_clock -name B -period 8 [get_ports b]\n";
        inputAlreadyDeclared = true;
    }
    constraints += R"(
set observed [get_property PERIOD [get_clocks -of_objects [get_pins m/CLKOUT0]]]
if {$observed < 4.5} {
    set_false_path -from [get_cells launch_reg] -to [get_cells q_reg]
}
)";
    const auto original = analyze(dir, design, {constraints});
    REQUIRE(original->constraints);
    CHECK(original->constraints->pathExceptions.size() == 1);
    CHECK(std::ranges::any_of(original->constraints->tclClockReads, [](const auto& entry) {
        const auto& read = entry.first;
        return read.inferred && read.property == constraints::TclClockReadProperty::Period &&
               read.value == constraints::TclClockReadValue(4.0);
    }));
    const auto suggestion = engine::suggestConstraints(*original);
    UNSCOPED_INFO(suggestion.text);
    CHECK(suggestion.withheldClockPeriods == (inputAlreadyDeclared ? 0 : 1));
    CHECK(suggestion.text.find("create_clock -name b ") == std::string::npos);
    CHECK(suggestion.text.find("create_clock -name c ") != std::string::npos);
    CHECK((suggestion.text.find("would supply a period used by an existing Tcl clock read") != std::string::npos) ==
          !inputAlreadyDeclared);
    const auto readback = analyze(dir, design, {constraints, suggestion.text});
    REQUIRE(readback->constraints);
    REQUIRE(readback->clocks);
    const auto pll = readback->clocks->find("top.m.CLKOUT0");
    REQUIRE(pll);
    CHECK(readback->clocks->verifiedPeriod(*pll) == 4);
    CHECK(readback->constraints->pathExceptions.size() == 1);
    CHECK(std::ranges::none_of(readback->diagnostics, [](const auto& d) { return d.code.starts_with("CON-TCL-"); }));
}

TEST_CASE("Suggested opaque declarations compare the property recorded by Tcl", "[engine][sdc-suggest]") {
    test::TempDir dir;
    auto original = *analyze(dir, R"(
module top(input d, output reg q);
    wire osc;
    OSC #(.FREQ_DIV(7), .DEVICE("GW1N-1")) osc_i (.OSCOUT(osc));
    always @(posedge osc) q <= d;
endmodule
)", {}, engine::ConstraintDialect::Auto, true);
    REQUIRE(original.clocks);
    const auto clockId = original.clocks->find("top.osc_i.OSCOUT");
    REQUIRE(clockId);
    const auto& clock = original.clocks->clock(*clockId);
    const auto period = original.clocks->verifiedPeriod(*clockId);
    REQUIRE(period);
    auto savedConstraints = std::make_shared<constraints::ConstraintSet>(*original.constraints);
    original.constraints = savedConstraints;

    using Property = constraints::TclClockReadProperty;
    using Value = constraints::TclClockReadValue;
    const auto compare = [&](Property property, Value value) {
        savedConstraints->tclClockReads.clear();
        savedConstraints->tclClockReads.emplace(constraints::TclClockRead{clock.name, clock.source, true, property,
                                                                         std::move(value)}, 0);
        return engine::suggestConstraints(original);
    };
    const auto name = compare(Property::Name, clock.name);
    CHECK(name.clocks == 0);
    CHECK(name.text.find("may change an existing Tcl clock read (NAME)") != std::string::npos);
    CHECK(compare(Property::Period, *period).clocks == 1);
    CHECK(compare(Property::Type, std::string("base")).clocks == 1);
    CHECK(compare(Property::IsGenerated, std::string("0")).clocks == 1);
}

TEST_CASE("Suggested clock names stay unique after readback", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const std::string design = R"(
module top(input clk_x, clk__x, clk_x_2, d, output reg q0, q1, q2);
    always @(posedge clk_x) q0 <= d;
    always @(posedge clk__x) q1 <= q0;
    always @(posedge clk_x_2) q2 <= q1;
endmodule
)";
    const std::string existing = "create_clock -name clk_x_3 -period 11\n";
    const auto result = analyze(dir, design, {existing});
    const auto suggestion = engine::suggestConstraints(*result);
    UNSCOPED_INFO(suggestion.text);
    CHECK(suggestion.clocks == 3);
    CHECK(suggestion.coveredPairs == 6);
    CHECK(suggestion.text.find("create_clock -name clk_x_4 -period 10.000 [get_ports {clk__x}]") != std::string::npos);

    const auto reapplied = analyze(dir, design, {existing, suggestion.text});
    REQUIRE(reapplied->clocks);
    REQUIRE(reapplied->clocks->clocks.size() == 4);
    for (const auto& [name, port] : std::vector<std::pair<std::string, std::string>>{
             {"clk_x", "top.clk_x"}, {"clk_x_2", "top.clk_x_2"}, {"clk_x_4", "top.clk__x"}}) {
        const auto id = reapplied->clocks->find(name);
        REQUIRE(id);
        CHECK(reapplied->clocks->clock(*id).sourceName == port);
        CHECK(reapplied->clocks->clock(*id).registers() == 1);
    }
    REQUIRE(reapplied->clocks->find("clk_x_3"));
    CHECK(reapplied->clocks->clock(*reapplied->clocks->find("clk_x_3")).periodNs == 11.0);
    CHECK(unknownPairs(*reapplied) == 0);
    CHECK(std::ranges::none_of(reapplied->diagnostics, [](const Diagnostic& d) {
        return d.code == "CON-DUPLICATE-CLOCK" || d.code == "CON-UNMATCHED";
    }));
}

TEST_CASE("Suggested clock selectors treat punctuation literally", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const std::string design = R"(
module top(input ca, cb, cc, d, output reg qa, qb, qc);
    always @(posedge ca) qa <= d;
    always @(posedge cb) qb <= qa;
    always @(posedge cc) qc <= qb;
endmodule
)";
    const std::string constraints = R"(
create_clock -name {data?a} -period 10 [get_ports ca]
create_clock -name data1a -period 11 [get_ports cb]
create_clock -name {other [0]} -period 12 [get_ports cc]
set_max_delay -datapath_only -from [get_clocks -regexp {data[?]a}] -to [get_clocks data1a] 6
)";
    const auto result = analyze(dir, design, {constraints});
    const auto suggestion = engine::suggestConstraints(*result);
    UNSCOPED_INFO(suggestion.text);
    CHECK(suggestion.groups == 2);
    CHECK(suggestion.coveredPairs == 2);

    using clock::ClockRelation;
    const auto reapplied = analyze(dir, design, {constraints, suggestion.text});
    const auto a = reapplied->clocks->find("data?a");
    const auto b = reapplied->clocks->find("data1a");
    const auto c = reapplied->clocks->find("other [0]");
    REQUIRE(a);
    REQUIRE(b);
    REQUIRE(c);
    CHECK(reapplied->clocks->relation(*b, *a) == ClockRelation::Unknown);
    CHECK(reapplied->clocks->reason(*a, *b).starts_with("set_max_delay"));
    CHECK(reapplied->clocks->relation(*a, *c) == ClockRelation::Asynchronous);
    CHECK(reapplied->clocks->relation(*b, *c) == ClockRelation::Asynchronous);
    CHECK(std::ranges::none_of(reapplied->diagnostics, [](const Diagnostic& d) {
        return d.code == "CON-GROUP-OVERLAP" || d.code == "CON-UNMATCHED";
    }));
}

TEST_CASE("Suggested clock definitions target literal input names", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const auto design = R"(
module top(input \clk?a , clk1a, d, output reg qa, qb);
    always @(posedge \clk?a ) qa <= d;
    always @(posedge clk1a) qb <= qa;
endmodule
)";
    const auto result = analyze(dir, design, {});
    const auto suggestion = engine::suggestConstraints(*result);
    const auto reapplied = analyze(dir, design, {suggestion.text});
    REQUIRE(reapplied->clocks->clocks.size() == 2);
    const auto literal = reapplied->clocks->find("clk_a");
    const auto other = reapplied->clocks->find("clk1a");
    REQUIRE(literal);
    REQUIRE(other);
    CHECK(reapplied->clocks->clock(*literal).sourceName == R"(top.\clk?a )");
    CHECK(reapplied->clocks->clock(*other).sourceName == "top.clk1a");
    CHECK(reapplied->clocks->clock(*literal).registers() == 1);
    CHECK(reapplied->clocks->clock(*other).registers() == 1);
    CHECK(unknownPairs(*reapplied) == 0);
}

TEST_CASE("Colliding input bit names preserve the original crossing on suggestion readback", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const std::string design = R"(
module top(input [1:0] a, input \a[1] , b, d, output reg qa, qb, qc, qd);
    reg launch, divided = 0;
    always @(posedge \a[1] ) begin
        launch <= d;
        divided <= ~divided;
    end
    always @(posedge a[1]) qa <= launch;
    always @(posedge divided) qb <= d;
    always @(posedge a[0]) qc <= d;
    always @(posedge b) qd <= d;
endmodule
)";
    const auto original = analyze(dir, design, {});
    REQUIRE(original->cdc);
    REQUIRE(original->cdc->paths.size() == 1);
    const auto suggested = engine::suggestConstraints(*original);
    UNSCOPED_INFO(suggested.text);
    CHECK(suggested.clocks == 2);
    CHECK(suggested.withheldClockTargets == 2);
    CHECK(suggested.groups == 1);
    CHECK(suggested.text.find("create_clock -name a_1 ") == std::string::npos);
    CHECK(suggested.text.find("confirm a unique input port bit for the clock from a[1]") != std::string::npos);
    CHECK(suggested.text.find("before declaring divided") != std::string::npos);
    const auto applied = analyze(dir, design, {suggested.text});
    REQUIRE(applied->clocks);
    CHECK(applied->clocks->clocks.size() == 5);
    CHECK(applied->clocks->find("a_0"));
    CHECK(applied->clocks->find("b"));
    REQUIRE(applied->cdc);
    REQUIRE(applied->cdc->paths.size() == 1);
    CHECK(applied->cdc->paths.front().relation == clock::ClockRelation::Unknown);
    CHECK(std::ranges::none_of(applied->diagnostics, [](const auto& d) { return d.code.starts_with("CON-"); }));
}

TEST_CASE("Suggested input clocks use declared port array indices", "[engine][sdc-suggest]") {
    test::TempDir dir;
    std::string design;
    std::string_view source;
    std::vector<std::string> names;
    SECTION("SystemVerilog scalar array and packed element bounds") {
        design = R"(
module top(input logic [0:0] single, input logic clocks[2], input logic [5:4] wide[2],
           input logic [4:5] reverse[3:2], input d, output reg qa, qb, qc, qd, qe);
    always @(posedge single[0]) qa <= d;
    always @(posedge clocks[1]) qb <= d;
    always @(posedge wide[0][5]) qc <= d;
    always @(posedge wide[1][4]) qd <= d;
    always @(posedge reverse[3][4]) qe <= d;
endmodule
)";
        source = "t.sv";
        names = {"single_0", "clocks_1", "wide_0_5", "wide_1_4", "reverse_3_4"};
    }
    SECTION("VHDL array of ascending vectors") {
        design = R"(
library ieee;
use ieee.std_logic_1164.all;
package pins is
    type pads is array (0 to 1) of std_logic_vector(4 to 5);
end package;
library ieee;
use ieee.std_logic_1164.all;
use work.pins.all;
entity top is
    port (clocks : in pads; d : in std_logic; qa, qb : out std_logic);
end entity;
architecture rtl of top is
begin
    process (clocks(0)(4)) begin
        if rising_edge(clocks(0)(4)) then qa <= d; end if;
    end process;
    process (clocks(1)(5)) begin
        if rising_edge(clocks(1)(5)) then qb <= d; end if;
    end process;
end architecture;
)";
        source = "t.vhd";
        names = {"clocks_0_4", "clocks_1_5"};
    }
    for (const auto dialect : {engine::ConstraintDialect::Auto, engine::ConstraintDialect::Quartus}) {
        const auto original = analyze(dir, design, {}, dialect, false, source);
        REQUIRE(original->clocks);
        REQUIRE(original->clocks->clocks.size() == names.size());
        const auto suggested = engine::suggestConstraints(*original);
        UNSCOPED_INFO(suggested.text);
        CHECK(suggested.clocks == names.size());
        CHECK(suggested.withheldClockTargets == 0);
        const auto readback = analyze(dir, design, {suggested.text}, dialect, false, source);
        REQUIRE(readback->clocks);
        REQUIRE(readback->clocks->clocks.size() == names.size());
        for (std::size_t i = 0; i < names.size(); ++i) {
            const auto id = readback->clocks->find(names[i]);
            REQUIRE(id);
            const auto& clock = readback->clocks->clock(*id);
            CHECK(clock.source == original->clocks->clocks[i].source);
            CHECK(clock.kind == clock::ClockKind::Constraint);
            CHECK(clock.periodNs == 10.0);
        }
        CHECK(std::ranges::none_of(readback->diagnostics, [](const auto& d) { return d.code.starts_with("CON-"); }));
    }
}

TEST_CASE("A shared clock alias cannot expand a suggested group to another family", "[engine][sdc-suggest]") {
    test::TempDir dir;
    const std::string design = R"(
module top(input ca, cb, cc, d, output reg qa, qb, qc);
    always @(posedge ca) qa <= d;
    always @(posedge cb) qb <= qa;
    always @(posedge cc) qc <= qb;
endmodule
)";
    const std::string constraints = R"(
create_clock -name A -period 10 [get_ports ca]
create_clock -name B -period 11 [get_ports cb]
create_clock -name C -period 12 [get_ports cc]
)";
    auto result = *analyze(dir, design, {constraints});
    auto clocks = std::make_shared<clock::ClockModel>(*result.clocks);
    const auto b = clocks->find("B");
    REQUIRE(b);
    clocks->clocks[b->index()].aliases.push_back("A");
    result.clocks = clocks;
    const auto suggestion = engine::suggestConstraints(result);
    CHECK(suggestion.groups == 1);
    CHECK(suggestion.coveredPairs == 1);
    CHECK(suggestion.unknownPairCount == 3);
    CHECK(suggestion.text.find("-group [get_clocks -include_generated_clocks {A}]") == std::string::npos);
    CHECK(suggestion.text.find("-group [get_clocks -include_generated_clocks {B}] "
                               "-group [get_clocks -include_generated_clocks {C}]") != std::string::npos);
}

TEST_CASE("Suggested groups use root order and cover each eligible family pair once", "[engine][sdc-suggest]") {
    using clock::ClockId;
    using clock::ClockKind;
    using clock::ClockRelation;
    auto clocks = std::make_shared<clock::ClockModel>();
    for (const auto* name : {"A_child", "A", "B_child", "B", "C", "D"}) {
        auto& clock = clocks->clocks.emplace_back();
        clock.name = name;
        clock.kind = ClockKind::Constraint;
    }
    const ClockId aChild{0}, a{1}, bChild{2}, b{3}, c{4}, d{5};
    clocks->clocks[aChild.index()].kind = ClockKind::Generated;
    clocks->clocks[aChild.index()].master = a;
    clocks->clocks[bChild.index()].kind = ClockKind::Generated;
    clocks->clocks[bChild.index()].master = b;
    clocks->initRelations();
    clocks->setRelation(a, aChild, ClockRelation::Synchronous, "generated clock");
    clocks->setRelation(b, bChild, ClockRelation::Synchronous, "generated clock");
    clocks->setDirectionalRelation(aChild, c, ClockRelation::Asynchronous, "one direction only");
    clocks->setGroupConflict(c, d, "incompatible declared clock groups");

    engine::AnalysisResult result;
    result.clocks = clocks;
    result.design = std::make_shared<ir::Design>();
    const auto suggestion = engine::suggestConstraints(result);
    CHECK(suggestion.unknownPairCount == 13);
    CHECK(suggestion.coveredPairs == 10);
    CHECK(suggestion.groups == 2);
    const auto pos = suggestion.text.find("set_clock_groups");
    REQUIRE(pos != std::string::npos);
    CHECK(suggestion.text.substr(pos) ==
          "set_clock_groups -asynchronous -group [get_clocks -include_generated_clocks {A}] "
          "-group [get_clocks -include_generated_clocks {B}] -group [get_clocks -include_generated_clocks {D}]\n"
          "set_clock_groups -asynchronous -group [get_clocks -include_generated_clocks {B}] "
          "-group [get_clocks -include_generated_clocks {C}]\n"
          "# VERIFY: 3 clock pair(s) with unresolved directions need manual timing review.\n");
}
