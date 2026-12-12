#include "clock/ClockAnalyzer.h"
#include "graph/ConstantEvaluator.h"

#include "../DesignUtil.h"

#include <catch2/catch_test_macros.hpp>

using namespace opencdc;
using namespace opencdc::clock;

namespace {

struct ClockRun {
    test::BuiltDesign built;
    std::unique_ptr<graph::DesignView> view;
    constraints::ConstraintSet cons;
    std::shared_ptr<const ClockModel> model;
    std::vector<Diagnostic> diags;

    [[nodiscard]] const RegisterClocking& reg(std::string_view hierQ) const {
        auto [inst, r] = test::findRegister(*built.design, hierQ);
        return model->registers.at(view->globalRegister(inst, r));
    }
    [[nodiscard]] ClockId id(std::string_view name) const {
        auto c = model->find(name);
        REQUIRE(c);
        return *c;
    }
    [[nodiscard]] const Clock& clock(std::string_view name) const { return model->clock(id(name)); }
    [[nodiscard]] ClockRelation rel(std::string_view a, std::string_view b) const {
        return model->relation(id(a), id(b));
    }
    [[nodiscard]] std::string clockName(std::string_view hierQ, std::size_t k = 0) const {
        const auto& r = reg(hierQ);
        REQUIRE(r.clocks.size() > k);
        return model->clock(r.clocks[k].clock).name;
    }
    [[nodiscard]] std::size_t countCode(std::string_view c) const {
        return static_cast<std::size_t>(std::ranges::count_if(diags, [&](const Diagnostic& d) { return d.code == c; }));
    }
};

ClockRun analyze(std::string_view verilog, std::string_view sdc = "", std::string top = "top") {
    ClockRun run;
    run.built = test::buildDesign(verilog, std::move(top));
    run.view = std::make_unique<graph::DesignView>(*run.built.design);
    CollectingDiagnosticSink sink;
    constraints::DesignObjectResolver resolver(*run.view);
    if (!sdc.empty())
        constraints::parseSdc(sdc, "t.sdc", resolver, run.cons, sink);
    run.model = analyzeClocks(*run.view, run.cons, sink);
    run.diags = sink.take();
    for (const auto& d : run.diags)
        UNSCOPED_INFO(format(d));
    return run;
}

constexpr const char* kTwoClocks = "module top(input clk_a, input clk_b, input d, output reg qa, output reg qb);\n"
                                   "  always @(posedge clk_a) qa <= d;\n"
                                   "  always @(posedge clk_b) qb <= qa;\n"
                                   "endmodule\n";

} // namespace

TEST_CASE("Clock relation reasons preserve both directions across overrides", "[clock]") {
    ClockModel model;
    model.clocks.resize(3);
    model.initRelations();
    const ClockId a{0}, b{1}, c{2};
    const SourceLocation master{"clock with spaces.xdc", 5, 2};
    const SourceLocation cut{"exclusions.xdc", 17, 3};
    const auto masterSource = model.registerRelationSources(master);
    const auto exceptionSource = model.registerRelationSources(cut);
    CHECK(model.reason(a, a) == "same clock");
    CHECK(model.reason(b, a).empty());

    model.setRelation(b, a, ClockRelation::Synchronous, "shared root", masterSource);
    model.setRelation(a, c, ClockRelation::Exclusive, "other pair");
    CHECK(model.reason(a, b) == "shared root");
    CHECK(model.reason(b, a) == "shared root");
    model.setDirectionalRelation(a, b, ClockRelation::Asynchronous, "forward exception", exceptionSource);
    CHECK(model.relation(a, b) == ClockRelation::Asynchronous);
    CHECK(model.relation(b, a) == ClockRelation::Synchronous);
    CHECK(model.reason(b, a) == "shared root");
    REQUIRE(model.relationSources(a, b).size() == 1);
    CHECK(model.relationSources(a, b).front() == cut);
    REQUIRE(model.relationSources(b, a).size() == 1);
    CHECK(model.relationSources(b, a).front() == master);
    model.setDirectionalRelation(b, a, ClockRelation::Unknown, {});
    CHECK(model.reason(a, b) == "forward exception");
    CHECK(model.reason(b, a).empty());
    CHECK(model.relationSources(b, a).empty());
    model.setDirectionalRelation(b, a, ClockRelation::Synchronous, "shared root", masterSource);
    CHECK(model.reason(b, a) == "shared root");
    CHECK(model.reason(c, a) == "other pair");
    CHECK(model.relationSources(c, a).empty());

    auto copy = model;
    copy.setUnverifiedTiming(a, b, "both directions unverified");
    CHECK(copy.reason(a, b) == "both directions unverified");
    CHECK(copy.reason(b, a) == "both directions unverified");
    CHECK_FALSE(copy.permitsSyncInference(a, b));
    CHECK_FALSE(copy.permitsSyncInference(b, a));
    CHECK(copy.relationSources(a, b).empty());
    CHECK(copy.relationSources(b, a).empty());
    CHECK(model.reason(a, b) == "forward exception");
    model.setRelation(a, b, ClockRelation::Exclusive, "new shared reason");
    CHECK(model.reason(a, b) == "new shared reason");
    CHECK(model.reason(b, a) == "new shared reason");
    model.initRelations();
    CHECK(model.relation(a, b) == ClockRelation::Unknown);
    CHECK(model.reason(a, b).empty());
    CHECK(model.reason(b, a).empty());
    CHECK(model.reason(c, c) == "same clock");
    CHECK(model.relationSources(a, b).empty());
}

TEST_CASE("Physical indexed address proofs keep timing-scoped values separate", "[clock][indexed]") {
    ir::ModuleBody body;
    body.name = "top";
    ir::Net tiedNet;
    tiedNet.name = "declared";
    const auto tied = body.addNet(std::move(tiedNet));
    ir::Connection connection;
    connection.lhs = body.netSig(tied);
    connection.rhs = ir::SigSpec::constant(1, 1);
    body.connections.push_back(std::move(connection));
    ir::Cell invert;
    invert.kind = ir::CellKind::Not;
    invert.width = 1;
    invert.inputs = {body.netSig(tied)};
    const auto selector = body.addCell(std::move(invert));
    ir::Cell lookup;
    lookup.kind = ir::CellKind::DynSelect;
    lookup.width = lookup.elemWidth = 1;
    lookup.rangeLeft = 1;
    lookup.inputs = {ir::SigSpec::constant(2, 2), selector};
    ir::Design design;
    const auto inst = design.addTop(design.addBody(std::move(body)));
    graph::DesignView view(design);
    const graph::BitRef boundary{inst, tied, 0};
    const auto stop = [&](const graph::BitRef& bit) { return bit == boundary; };
    const auto observed = view.bitOf(inst, selector, 0);
    REQUIRE(observed);
    for (const bool timingFirst : {false, true}) {
        CAPTURE(timingFirst);
        const graph::ConstantEvaluator levels(view, nullptr, stop);
        if (timingFirst)
            CHECK_FALSE(levels.value(*observed));
        const auto read = levels.fixedIndexedRead(inst, lookup);
        REQUIRE(read);
        CHECK(read->sourceBit(0) == 0u);
        const auto address = levels.indexedSelector(inst, lookup);
        CHECK(address.mask == 1u);
        CHECK(address.value == 0u);
        CHECK_FALSE(levels.value(*observed));
    }
}

TEST_CASE("Single primary clock", "[clock]") {
    auto r = analyze("module top(input clk, input d, output reg q1, output reg q2);\n"
                     "  always @(posedge clk) begin q1 <= d; q2 <= q1; end\n"
                     "endmodule\n");
    REQUIRE(r.model->clocks.size() == 1);
    const auto& c = r.clock("clk");
    CHECK(c.kind == ClockKind::Primary);
    CHECK(c.posedgeRegisters == 2);
    CHECK(r.reg("top.q1").status == ClockStatus::Resolved);
    CHECK(r.reg("top.q1").clocks[0].edge == ir::Edge::Pos);
}

TEST_CASE("Different clock names alone do not mean asynchronous", "[clock][relation]") {
    auto r = analyze(kTwoClocks);
    REQUIRE(r.model->clocks.size() == 2);
    CHECK(r.rel("clk_a", "clk_b") == ClockRelation::Unknown);
    CHECK(r.model->reason(r.id("clk_a"), r.id("clk_b")).find("independent sources") != std::string::npos);
    CHECK(r.countCode("CLK-RELATION-UNKNOWN") == 1);
}

TEST_CASE("A fitter-only Quartus JTAG clock cannot clock an RTL data port", "[clock][constraints]") {
    const std::string constraints = R"(
        create_clock -period 10 -name a [get_ports clk_a]
        create_clock -period 13 -name b [get_ports clk_b]
        create_clock -period 40 -name debug_tck [get_ports altera_reserved_tck]
        set_clock_groups -asynchronous -group [get_clocks debug_tck]
        set_clock_groups -asynchronous -group [get_clocks missing]
        set_input_delay -clock debug_tck 0 [get_ports d]
    )";
    const auto absent = analyze(kTwoClocks, constraints);
    REQUIRE(absent.model->clocks.size() == 2);
    CHECK(absent.rel("a", "b") == ClockRelation::Unknown);
    CHECK(absent.model->inputDelayClocks == std::vector<std::optional<ClockEdge>>{std::nullopt});
    const auto group = std::ranges::find_if(absent.diags, [](const Diagnostic& d) {
        return d.message.starts_with("set_clock_groups: clock 'debug_tck'");
    });
    REQUIRE(group != absent.diags.end());
    CHECK(group->severity == Severity::Info);
    CHECK(group->notes == std::vector<std::string>{"TCK declaration at t.sdc:4"});
    CHECK(std::ranges::any_of(absent.diags, [](const Diagnostic& d) {
        return d.severity == Severity::Warning && d.message == "set_clock_groups: no clock matches 'missing'";
    }));
    CHECK(std::ranges::any_of(absent.diags, [](const Diagnostic& d) {
        return d.severity == Severity::Warning && d.message.starts_with("set_input_delay: clock 'debug_tck'");
    }));

    const auto present = analyze(R"(
        module top(input clk_a, clk_b, altera_reserved_tck, d, output reg qa, qb, qt);
            always @(posedge clk_a) qa <= d;
            always @(posedge clk_b) qb <= qa;
            always @(posedge altera_reserved_tck) qt <= d;
        endmodule
    )", constraints);
    REQUIRE(present.model->clocks.size() == 3);
    CHECK(present.cons.fitterJtagClocks.empty());
    CHECK(present.clockName("top.qt") == "debug_tck");
    CHECK(present.rel("debug_tck", "a") == ClockRelation::Asynchronous);
    CHECK(present.rel("a", "b") == ClockRelation::Unknown);
    CHECK(present.model->inputDelayClocks == std::vector<std::optional<ClockEdge>>{ClockEdge{present.id("debug_tck")}});
    CHECK(present.countCode("CON-UNMATCHED") == 1);
}

TEST_CASE("set_clock_groups -asynchronous", "[clock][relation][constraints]") {
    auto r = analyze(kTwoClocks, "create_clock -name A -period 10 [get_ports clk_a]\n"
                                 "create_clock -name B -period 4 [get_ports clk_b]\n"
                                 "set_clock_groups -asynchronous -group A -group B\n");
    REQUIRE(r.model->clocks.size() == 2);
    CHECK(r.clockName("top.qa") == "A");
    CHECK(r.clockName("top.qb") == "B");
    CHECK(r.clock("A").periodNs == 10.0);
    CHECK(r.clock("A").kind == ClockKind::Constraint);
    CHECK(r.rel("A", "B") == ClockRelation::Asynchronous);
    CHECK(r.rel("B", "A") == ClockRelation::Asynchronous);
    CHECK(r.model->reason(r.id("A"), r.id("B")).find("t.sdc:3") != std::string::npos);
    CHECK(r.countCode("CLK-RELATION-UNKNOWN") == 0);
}

TEST_CASE("A single -group is asynchronous to every other clock", "[clock][relation][constraints]") {
    auto r = analyze(kTwoClocks, "set_clock_groups -asynchronous -group [get_clocks clk_a]\n");
    CHECK(r.rel("clk_a", "clk_b") == ClockRelation::Asynchronous);
}

TEST_CASE("Clock filters preserve the scope of groups and clock exceptions", "[clock][relation][constraints]") {
    const std::string clocks =
        "create_clock -name A -period 10 [get_ports clk_a]\n"
        "create_clock -name B -period 13 [get_ports clk_b]\n"
        "create_generated_clock -add -name G -master_clock A -divide_by 2 [get_ports clk_b]\n"
        "create_clock -name external -period 9\n";
    const auto grouped = analyze(kTwoClocks, clocks +
        "set_clock_groups -asynchronous -group "
        "[get_clocks -include_generated_clocks -filter {IS_GENERATED && MASTER_CLOCK == A} A] -group B\n"
        "set_input_delay -clock [get_clocks -filter {IS_VIRTUAL}] 0 [get_ports d]\n");
    CHECK(grouped.countCode("CON-UNMATCHED") == 0);
    CHECK(grouped.rel("A", "B") == ClockRelation::Unknown);
    CHECK(grouped.rel("G", "B") == ClockRelation::Asynchronous);
    CHECK(grouped.rel("A", "G") == ClockRelation::Synchronous);
    REQUIRE(grouped.model->inputDelayClocks.size() == 1);
    CHECK(grouped.model->inputDelayClocks.front() == ClockEdge{grouped.id("external"), ir::Edge::Pos});

    const auto exception = analyze(kTwoClocks, clocks +
        "set_false_path -from [get_clocks -regexp -nocase a] -to [get_clocks -filter {IS_USER_GENERATED}]\n");
    CHECK(exception.countCode("CON-UNMATCHED") == 0);
    CHECK(exception.rel("A", "B") == ClockRelation::Unknown);
    CHECK(exception.rel("A", "G") == ClockRelation::Asynchronous);

    const auto empty = analyze(kTwoClocks, clocks +
        "set_clock_groups -logically_exclusive -group [get_clocks -filter {NAME == absent}] -group B\n");
    CHECK(empty.countCode("CON-UNMATCHED") == 1);
    CHECK(empty.rel("A", "B") == ClockRelation::Unknown);

    const auto typed = analyze(kTwoClocks,
        "create_clock -name 1 -period 10 [get_ports clk_a]\n"
        "create_clock -name TRUE -period 13 [get_ports clk_b]\n"
        "set_input_delay -clock [get_clocks -filter {NAME == 1}] 0 [get_ports d]\n"
        "set_output_delay -clock [get_clocks -filter {IS_VIRTUAL != invalid}] 0 [get_ports qa]\n");
    REQUIRE(typed.model->inputDelayClocks.size() == 1);
    CHECK(typed.model->inputDelayClocks.front() == ClockEdge{typed.id("1"), ir::Edge::Pos});
    CHECK(typed.countCode("CON-PARSE") >= 1);
    CHECK(typed.model->outputDelayClocks.empty());
}

TEST_CASE("Exclusive clock groups", "[clock][relation][constraints]") {
    auto r = analyze(kTwoClocks, "set_clock_groups -logically_exclusive -group clk_a -group clk_b\n");
    CHECK(r.rel("clk_a", "clk_b") == ClockRelation::Exclusive);
}

TEST_CASE("Clock PERIOD filters compare numbers and preserve unknown periods", "[clock][constraints]") {
    constexpr auto design = R"(
        module top(input clk_a, clk_b, clk_derived, d, output reg qa, qb);
            always @(posedge clk_a) qa <= d;
            always @(posedge clk_b) qb <= qa;
        endmodule
    )";
    const auto r = analyze(design, R"(
        create_clock -name A -period 9.5 [get_ports clk_a]
        create_generated_clock -name G -master_clock A -divide_by 2 [get_ports clk_derived]
        create_clock -name slow -period 100
        set_input_delay -clock [get_clocks -filter {PERIOD == 9.5e0} {A G slow}] 0 [get_ports d]
        set_input_delay -clock [get_clocks -filter {period >= 19 && period <= "19.000 "} {A G slow}] 0 [get_ports d]
        set_input_delay -clock [get_clocks -filter {PERIOD > 99.5} {A G slow}] 0 [get_ports d]
        set_input_delay -clock [get_clocks -filter {!(PERIOD < 19 || PERIOD > 19) && NAME == G} {G clk_b}] 0 [get_ports d]
        set_input_delay -clock [get_clocks -filter {PERIOD == 9.5e0}] 0 [get_ports d]
        set_input_delay -clock [get_clocks -filter {PERIOD != 19} {G clk_b}] 0 [get_ports d]
        set_input_delay -clock [get_clocks -filter {!(PERIOD >= 19)} clk_b] 0 [get_ports d]
        set_input_delay -clock [get_clocks -filter {NAME == clk_b || PERIOD > 0} clk_b] 0 [get_ports d]
        set_input_delay -clock [get_clocks -filter {!(NAME == A && PERIOD > 0)} clk_b] 0 [get_ports d]
        set_input_delay -clock [get_clocks -filter {!(MASTER_CLOCK == A)} clk_b] 0 [get_ports d]
        set_clock_groups -logically_exclusive -group [get_clocks -filter {!(PERIOD >= 0)} clk_b] -group A
    )");
    CHECK(r.clock("G").periodNs == 19.0);
    CHECK_FALSE(r.clock("clk_b").periodNs);
    CHECK(r.model->inputDelayClocks == std::vector<std::optional<ClockEdge>>{
        ClockEdge{r.id("A")}, ClockEdge{r.id("G")}, ClockEdge{r.id("slow")}, ClockEdge{r.id("G")},
        std::nullopt, std::nullopt, std::nullopt, ClockEdge{r.id("clk_b")}, ClockEdge{r.id("clk_b")}, std::nullopt});
    CHECK(r.countCode("CON-UNMATCHED") == 4);
    CHECK(r.countCode("CON-GROUP-UNRESOLVED") == 1);
    CHECK(r.rel("A", "clk_b") == ClockRelation::Unknown);
}

TEST_CASE("Clock numeric filters reject invalid operands and nonnumeric property comparisons", "[clock][constraints]") {
    const auto r = analyze(kTwoClocks, R"(
        create_clock -name A -period 10 [get_ports clk_a]
        set_output_delay -clock [get_clocks -filter {PERIOD < NaN}] 0 [get_ports qa]
        set_output_delay -clock [get_clocks -filter {PERIOD >= 1e309}] 0 [get_ports qa]
        set_output_delay -clock [get_clocks -filter {PERIOD == 10ns}] 0 [get_ports qa]
        set_output_delay -clock [get_clocks -filter {PERIOD =~ *}] 0 [get_ports qa]
        set_output_delay -clock [get_clocks -filter {NAME >= A}] 0 [get_ports qa]
    )");
    CHECK(r.model->outputDelayClocks.empty());
    CHECK(std::ranges::count_if(r.diags, [](const Diagnostic& d) {
        return d.code == "CON-PARSE" && d.message.starts_with("get_clocks:");
    }) == 5);
}

TEST_CASE("Clock periods propagate through mixed generated and inferred clocks before filtering", "[clock][constraints]") {
    const auto r = analyze(R"(
        module top(input clk, tap, clk_other, d, output reg q, late_q, fallback_q);
            (* OPENCDC_CLOCK_RATIO = "2" *) reg div;
            (* OPENCDC_CLOCK_RATIO = "2", OPENCDC_CLOCK_INPUT_PERIOD = "100" *) reg div_late;
            (* OPENCDC_CLOCK_RATIO = "2", OPENCDC_CLOCK_INPUT_PERIOD = "12.5" *) reg div_fallback;
            always @(posedge clk) div <= ~div;
            always @(posedge div) q <= d;
            always @(posedge tap) div_late <= ~div_late;
            always @(posedge div_late) late_q <= d;
            always @(posedge clk_other) div_fallback <= ~div_fallback;
            always @(posedge div_fallback) fallback_q <= d;
        endmodule
    )", R"(
        create_clock -name sys -period 10 [get_ports clk]
        create_generated_clock -name external_sample -source [get_nets div] -divide_by 2 [get_ports tap]
        set_input_delay -clock [get_clocks -filter {PERIOD == 80} {top.div top.div_late top.div_fallback}] 0 [get_ports d]
        set_input_delay -clock [get_clocks -filter {PERIOD == 80}] 0 [get_ports d]
    )");
    CHECK(r.clock("top.div").periodNs == 20.0);
    CHECK(r.clock("external_sample").periodNs == 40.0);
    CHECK(r.clock("external_sample").periodBasis == "top.div");
    CHECK(r.clock("top.div_late").periodNs == 80.0);
    CHECK(r.clock("top.div_late").periodBasis == "external_sample");
    CHECK(r.clock("top.div_fallback").periodNs == 25.0);
    CHECK(r.clock("top.div_fallback").periodBasis == "the configured input period");
    REQUIRE(r.model->inputDelayClocks.size() == 2);
    CHECK(r.model->inputDelayClocks.front() == ClockEdge{r.id("top.div_late"), ir::Edge::Pos});
    CHECK_FALSE(r.model->inputDelayClocks.back());
    CHECK(r.countCode("CON-UNMATCHED") == 1);
    CHECK(r.countCode("CON-INPUT-PERIOD") == 1);
}

TEST_CASE("An edge-defined clock can drive another generated waveform", "[clock][constraints]") {
    const auto result = analyze(R"(
        module top(input clk, d, output reg q);
            reg div = 0, second = 0;
            always @(posedge clk) div <= ~div;
            always @(posedge div) second <= ~second;
            always @(posedge second) q <= d;
        endmodule
    )", R"(
        create_clock -name A -period 10 -waveform {7 2} [get_ports clk]
        create_generated_clock -name B -source [get_ports clk] -edges {1 2 5} [get_nets div]
        create_generated_clock -name C -source [get_nets div] -edges {2 3 6} -invert [get_nets second]
        set_input_delay -clock [get_clocks -filter {NAME == C && PERIOD == 40}] 0 [get_ports d]
    )");
    CHECK(result.clock("B").waveform == std::vector<double>{7, 12});
    CHECK(result.clock("C").waveform == std::vector<double>{27, 52});
    CHECK(result.clock("C").periodNs == 40);
    CHECK(result.clock("C").periodBasis == "B");
    CHECK(result.countCode("CON-PARSE") == 0);
    REQUIRE(result.model->inputDelayClocks.size() == 1);
    CHECK(result.model->inputDelayClocks.front() == ClockEdge{result.id("C"), ir::Edge::Pos});
}

TEST_CASE("A numeric clock waveform is available to downstream edge selection", "[clock][constraints]") {
    const auto result = analyze(R"(
        module top(input clk, d, output reg q);
            reg div = 0, second = 0;
            always @(posedge clk) div <= ~div;
            always @(posedge div) second <= ~second;
            always @(posedge second) q <= d;
        endmodule
    )", R"(
        create_clock -name A -period 10 -waveform {7 2} [get_ports clk]
        create_generated_clock -name B -source [get_ports clk] -divide_by 2 -duty_cycle 25 -invert [get_nets div]
        create_generated_clock -name C -source [get_nets div] -edges {2 4 5} [get_nets second]
        if {[get_property PERIOD [get_clocks C]] == 25} {set_input_delay -clock C 0 [get_ports d]}
    )");
    CHECK(result.clock("B").waveform == std::vector<double>{12, 27});
    CHECK(result.clock("C").waveform == std::vector<double>{27, 47});
    CHECK(result.clock("C").periodNs == 25);
    CHECK(result.countCode("CON-GENERATED-WAVEFORM") == 0);
    REQUIRE(result.model->inputDelayClocks.size() == 1);
    CHECK(result.model->inputDelayClocks.front() == ClockEdge{result.id("C"), ir::Edge::Pos});
}

TEST_CASE("Clock periods stay unknown when generated clock masters form a cycle", "[clock][constraints]") {
    const auto r = analyze(kTwoClocks, R"(
        create_generated_clock -name A -master_clock B [get_ports clk_a]
        create_generated_clock -name B -master_clock A [get_ports clk_b]
        set_input_delay -clock [get_clocks -filter {!(PERIOD < 10)} A] 0 [get_ports d]
    )");
    CHECK_FALSE(r.clock("A").periodNs);
    CHECK_FALSE(r.clock("B").periodNs);
    REQUIRE(r.model->inputDelayClocks.size() == 1);
    CHECK_FALSE(r.model->inputDelayClocks.front());
    CHECK(r.countCode("CON-UNMATCHED") == 1);
}

TEST_CASE("Reference pins preserve the polarity of forwarded and traced clocks", "[clock][constraints]") {
    const auto r = analyze(R"(
        module forward(input clk, keep, select, output r);
            wire pass = clk & keep;
            assign r = select ? ~pass : 1'bx;
        endmodule
        module top(input clk_a, clk_b, d, output ref_inv, ref_fixed, data_alias, output reg q);
            assign ref_inv = ~clk_a;
            assign data_alias = d;
            forward f(clk_a, 1'b1, 1'b1, ref_fixed);
            always @(posedge clk_a) q <= d;
        endmodule
    )", R"(
        create_clock -name A -period 10 [get_ports clk_a]
        create_clock -name B -period 13 [get_ports clk_b]
        create_clock -name external -period 9
        set_input_delay -reference_pin [get_ports ref_inv] 0 [get_ports d]
        set_input_delay -clock A -clock_fall -reference_pin ref_inv 0 [get_ports d]
        set_input_delay -clock [get_clocks -filter {NAME == A}] -reference_pin [get_pins q_reg/C] 0 [get_ports d]
        set_input_delay -clock B -reference_pin [get_ports ref_inv] 0 [get_ports d]
        set_input_delay -reference_pin [get_ports data_alias] 0 [get_ports d]
        set_input_delay -clock external -reference_pin [get_ports clk_a] 0 [get_ports d]
        set_input_delay -clock A -reference_pin [get_ports ref_fixed] 0 [get_ports d]
        set_input_delay -clock A -clock_fall -reference_pin [get_ports ref_fixed] 0 [get_ports d]
    )");
    CHECK(r.model->inputDelayClocks == std::vector<std::optional<ClockEdge>>{
        ClockEdge{r.id("A"), ir::Edge::Neg}, ClockEdge{r.id("A"), ir::Edge::Pos}, ClockEdge{r.id("A")},
        std::nullopt, std::nullopt, std::nullopt, ClockEdge{r.id("A"), ir::Edge::Neg}, ClockEdge{r.id("A")}});
    CHECK(r.model->clocks.size() == 3);
    CHECK(r.countCode("CON-UNMATCHED") == 3);
}

TEST_CASE("Reference pins on a clock mux require a unique clock and polarity", "[clock][constraints]") {
    const auto r = analyze(R"(
        module top(input clk_a, clk_b, select, d, output reg q, r);
            wire ref_mux = select ? clk_a : clk_b;
            wire ref_both = select ? clk_a : ~clk_a;
            always @(posedge ref_mux) q <= d;
            always @(posedge ref_both) r <= d;
        endmodule
    )", R"(
        create_clock -name A -period 10 [get_ports clk_a]
        create_clock -name B -period 13 [get_ports clk_b]
        set_input_delay -clock B -reference_pin [get_pins q_reg/C] 0 [get_ports d]
        set_input_delay -reference_pin [get_pins q_reg/C] 0 [get_ports d]
        set_input_delay -clock A -reference_pin [get_pins r_reg/C] 0 [get_ports d]
    )");
    CHECK(r.model->inputDelayClocks == std::vector<std::optional<ClockEdge>>{
        ClockEdge{r.id("B")}, std::nullopt, std::nullopt});
    CHECK(r.countCode("CON-PARSE") == 2);
}

TEST_CASE("An unresolved clock branch prevents implicit master or reference selection", "[clock][constraints]") {
    const auto result = analyze(R"(
        module top(input clk, mode, select_arm, d, a, b, output ref_pin, out_a, out_b, output reg sample);
            wire suspect = mode ? clk : 1'bx;
            (* OPENCDC_CLOCK_RATIO = "2", OPENCDC_CLOCK_INPUT_PERIOD = "10" *) reg q;
            assign ref_pin = select_arm ? suspect : ~clk;
            assign out_a = a;
            assign out_b = b;
            always @(posedge ref_pin) q <= d;
            always @(posedge q) sample <= d;
        endmodule
    )", R"(
        create_clock -name P -period 10 [get_ports clk]
        create_generated_clock -name Implicit -source [get_ports ref_pin] -divide_by 2 [get_ports out_a]
        create_generated_clock -name Explicit -source [get_ports ref_pin] -master_clock P -divide_by 2 [get_ports out_b]
        set_input_delay -reference_pin [get_ports ref_pin] 0 [get_ports d]
        set_input_delay -clock P -reference_pin [get_ports ref_pin] 0 [get_ports d]
    )");
    CHECK(result.reg("top.q").status == ClockStatus::Unresolved);
    CHECK(result.reg("top.q").clocks == std::vector<ClockEdge>{ClockEdge{result.id("P"), ir::Edge::Neg}});
    CHECK_FALSE(result.clock("Implicit").master.valid());
    CHECK_FALSE(result.clock("Implicit").periodNs);
    CHECK(result.clock("Explicit").master == result.id("P"));
    CHECK(result.clock("Explicit").periodNs == 20);
    CHECK(result.clock("Explicit").waveform.empty());
    CHECK_FALSE(result.model->verifiedPeriod(result.id("Explicit")));
    CHECK(result.rel("P", "Explicit") == ClockRelation::Unknown);
    CHECK_FALSE(result.clock(result.clockName("top.sample")).master.valid());
    CHECK_FALSE(result.clock(result.clockName("top.sample")).periodNs);
    CHECK(result.model->inputDelayClocks ==
          std::vector<std::optional<ClockEdge>>{std::nullopt, std::nullopt});
    CHECK(result.countCode("CON-UNMATCHED") == 3);
    CHECK(result.countCode("CLK-UNRESOLVED") == 2);
}

TEST_CASE("Inverted clocks keep the clock and flip the edge", "[clock]") {
    auto r = analyze("module top(input clk, input d, output reg q1, output reg q2, output reg q3);\n"
                     "  wire nclk = ~clk;\n"
                     "  always @(posedge nclk) q1 <= d;\n"
                     "  always @(negedge clk) q2 <= d;\n"
                     "  always @(negedge nclk) q3 <= d;\n"
                     "endmodule\n");
    REQUIRE(r.model->clocks.size() == 1);
    CHECK(r.reg("top.q1").clocks[0].edge == ir::Edge::Neg);
    CHECK(r.reg("top.q2").clocks[0].edge == ir::Edge::Neg);
    CHECK(r.reg("top.q3").clocks[0].edge == ir::Edge::Pos);
    CHECK(r.clock("clk").negedgeRegisters == 2);
}

TEST_CASE("Clocks are traced through hierarchy and assignments", "[clock]") {
    auto r = analyze("module leaf(input ck, input d, output reg q); always @(posedge ck) q <= d; endmodule\n"
                     "module mid(input c, input d, output q); wire cc; assign cc = c; leaf u (.ck(cc), .d(d), .q(q)); endmodule\n"
                     "module top(input sysclk, input d, output q);\n"
                     "  wire k;\n"
                     "  assign k = sysclk;\n"
                     "  mid m (.c(k), .d(d), .q(q));\n"
                     "endmodule\n");
    CHECK(r.clockName("top.m.u.q") == "sysclk");
}

TEST_CASE("Same-edge gate control can create a separate clock domain", "[clock][gating]") {
    auto r = analyze("module top(input clk, input en_in, input d, output reg q, output reg en);\n"
                     "  always @(posedge clk) en <= en_in;\n"
                     "  wire gclk = clk & en;\n"
                     "  always @(posedge gclk) q <= d;\n"
                     "endmodule\n");
    const auto& rc = r.reg("top.q");
    CHECK(rc.status == ClockStatus::Resolved);
    CHECK(r.clockName("top.q") == "top.gclk");
    CHECK(rc.gated);
    REQUIRE(rc.gatingSignals.size() == 1);
    CHECK(r.view->name(rc.gatingSignals[0]) == "top.en");
    CHECK(r.model->clocks.size() == 2);
    CHECK(r.rel("clk", "top.gclk") == ClockRelation::Unknown);
    CHECK(r.countCode("CLK-GATE-EDGE") == 1);
    CHECK(r.countCode("CLK-GATED") == 1);
}

TEST_CASE("Latch-based clock gating cell (ICG)", "[clock][gating]") {
    auto r = analyze("module icg(input clk, input en, output gclk);\n"
                     "  reg en_l;\n"
                     "  always @* if (!clk) en_l = en;\n"
                     "  assign gclk = clk & en_l;\n"
                     "endmodule\n"
                     "module top(input clk, input en, input d, output reg q);\n"
                     "  wire g;\n"
                     "  icg u_icg (.clk(clk), .en(en), .gclk(g));\n"
                     "  always @(posedge g) q <= d;\n"
                     "endmodule\n");
    CHECK(r.clockName("top.q") == "clk");
    CHECK(r.reg("top.q").gated);
}

TEST_CASE("A clock mux can introduce an edge independent of both inputs", "[clock][mux]") {
    auto r = analyze("module top(input clk_a, input clk_b, input sel, input d, output reg q, output reg qa, output reg qb);\n"
                     "  wire mclk = sel ? clk_b : clk_a;\n"
                     "  always @(posedge mclk) q <= d;\n"
                     "  always @(posedge clk_a) qa <= d;\n"
                     "  always @(posedge clk_b) qb <= d;\n"
                     "endmodule\n");
    const auto& rc = r.reg("top.q");
    CHECK(rc.muxed);
    REQUIRE(rc.clocks.size() == 1);
    CHECK(r.clockName("top.q") == "top.mclk");
    CHECK(r.rel("clk_a", "top.mclk") == ClockRelation::Unknown);
    CHECK(r.rel("clk_b", "top.mclk") == ClockRelation::Unknown);
    CHECK(r.countCode("CLK-MUX-EDGE") == 1);
    CHECK(r.countCode("CLK-MUX") == 1);
}

TEST_CASE("Divider register output used as a clock", "[clock][divider]") {
    auto r = analyze("module top(input clk, input d, output reg q);\n"
                     "  reg div = 1'b0;\n"
                     "  always @(posedge clk) div <= ~div;\n"
                     "  always @(posedge div) q <= d;\n"
                     "endmodule\n");
    REQUIRE(r.model->clocks.size() == 2);
    const auto& div = r.clock("top.div");
    CHECK(div.kind == ClockKind::Divider);
    CHECK(r.model->clock(div.master).name == "clk");
    CHECK(r.rel("clk", "top.div") == ClockRelation::Synchronous);
    CHECK(r.model->reason(r.id("clk"), r.id("top.div")).find("derived from 'clk'") != std::string::npos);
    CHECK(r.clockName("top.q") == "top.div");
}

TEST_CASE("Divider follows the physical mux output when input polarity can change", "[clock][divider]") {
    const auto r = analyze(R"(
        module top(input clk, sel, d, output reg q);
            wire selected = sel ? ~clk : clk;
            (* OPENCDC_CLOCK_RATIO = "2", OPENCDC_CLOCK_INPUT_PERIOD = "10" *) reg div = 0;
            always @(negedge selected) div <= ~div;
            always @(posedge div) q <= d;
        endmodule
    )", "create_clock -name A -period 10 [get_ports clk]\n");
    const auto& div = r.clock("top.div");
    CHECK(div.master == r.id("top.selected"));
    CHECK_FALSE(r.model->verifiedPeriod(r.id("top.div")));
    CHECK(r.rel("top.selected", "top.div") == ClockRelation::Synchronous);
    CHECK(r.rel("A", "top.div") == ClockRelation::Unknown);
    CHECK(r.model->reason(r.id("A"), r.id("top.div")).find("unverified clock mux selection") != std::string::npos);
    CHECK(r.clockName("top.q") == "top.div");
    CHECK(r.countCode("CLK-MUX-EDGE") == 1);
}

TEST_CASE("A declared divider master preserves the nominal period through a clock mux", "[clock][divider][constraints]") {
    const auto r = analyze(R"(
        module top(input clk_a, clk_b, sel, d, output reg q, bad);
            wire selected = sel ? clk_b : clk_a;
            (* OPENCDC_CLOCK_RATIO = "2" *) reg div = 0;
            (* OPENCDC_CLOCK_RATIO = "2" *) reg mismatch = 0;
            always @(posedge selected) begin
                div <= ~div;
                mismatch <= ~mismatch;
            end
            always @(posedge div) q <= d;
            always @(posedge mismatch) bad <= d;
        endmodule
    )", R"(
        create_clock -name A -period 10 [get_ports clk_a]
        create_clock -name B -period 14 [get_ports clk_b]
        create_generated_clock -name valid -source [get_nets selected] -master_clock B -divide_by 2 [get_nets div]
        create_generated_clock -name invalid -source [get_nets selected] -master_clock B -divide_by 3 [get_nets mismatch]
    )");
    CHECK(r.clock("valid").master == r.id("B"));
    CHECK(r.clock("valid").periodNs == 28);
    CHECK(r.clock("invalid").periodNs == 42);
    CHECK(r.countCode("CLK-DIVIDE-AMBIGUOUS") == 0);
    CHECK_FALSE(r.model->verifiedPeriod(r.id("valid")));
    CHECK_FALSE(r.model->verifiedPeriod(r.id("invalid")));
    CHECK(r.countCode("CON-PERIOD-MISMATCH") == 0);
}

TEST_CASE("Generated clock constraint on a divider", "[clock][divider][constraints]") {
    auto r = analyze("module top(input clk, input d, output reg q);\n"
                     "  reg div = 1'b0;\n"
                     "  always @(posedge clk) div <= ~div;\n"
                     "  always @(posedge div) q <= d;\n"
                     "endmodule\n",
                     "create_clock -name sys -period 10 [get_ports clk]\n"
                     "create_generated_clock -name half -source [get_pins div_reg/C] -divide_by 2 [get_pins div_reg/Q]\n");
    REQUIRE(r.model->clocks.size() == 2);
    const auto& half = r.clock("half");
    CHECK(half.kind == ClockKind::Generated);
    CHECK(r.model->clock(half.master).name == "sys");
    CHECK(half.periodNs == 20.0);
    CHECK(half.periodRatio == 2.0);
    CHECK(half.periodBasis == "sys");
    CHECK(r.clockName("top.q") == "half");
    CHECK(r.rel("sys", "half") == ClockRelation::Synchronous);
}

TEST_CASE("A declared register-output clock cannot repeat faster than two capture periods", "[clock][constraints]") {
    const auto r = analyze(R"(
        module top(input ref_clk, reset_n, unrelated, output wire clock_alias, output wire accepted_alias,
                   output wire independent, output reg sample);
          reg phase = 0, captured_clk = 0, accepted_clk = 0;
          always @(posedge ref_clk) begin
            if (!reset_n) begin phase <= 0; captured_clk <= 0; end
            else begin phase <= ~phase; captured_clk <= phase; end
          end
          always @(negedge ref_clk) accepted_clk <= ~accepted_clk;
          assign clock_alias = captured_clk;
          assign accepted_alias = accepted_clk;
          assign independent = unrelated;
          always @(posedge clock_alias) sample <= ~sample;
        endmodule
    )", R"(
        create_clock -name reference -period 20 [get_ports ref_clk]
        create_clock -name invalid -period 20 [list [get_ports independent] [get_ports clock_alias] [get_pins captured_clk_reg/Q]]
        create_clock -name valid -period 40 [get_pins accepted_clk_reg/Q]
    )");
    CHECK(r.countCode("CON-REGISTER-CLOCK-PERIOD") == 1);
    const auto warning = std::ranges::find(r.diags, "CON-REGISTER-CLOCK-PERIOD", &Diagnostic::code);
    REQUIRE(warning != r.diags.end());
    CHECK(warning->severity == Severity::Warning);
    CHECK(warning->location.line == 3);
    CHECK(warning->message.find("'top.captured_clk' needs at least 40 ns") != std::string::npos);
    CHECK(r.clock("invalid").periodNs == 20.0);
    CHECK(r.clock("invalid").sourceName == "top.independent");
    CHECK_FALSE(r.model->verifiedPeriod(r.id("invalid")));
    CHECK(r.model->verifiedPeriod(r.id("valid")) == 40.0);
    CHECK(r.clock("valid").periodNs == 40.0);
    CHECK(r.clockName("top.sample") == "invalid");

    const auto shared = analyze(R"(
        module top(input ref_clk, output reg divided = 0);
          always @(posedge ref_clk) divided <= ~divided;
        endmodule
    )", "create_clock -name shared -period 20 [list [get_ports ref_clk] [get_pins divided_reg/Q]]\n");
    CHECK(shared.countCode("CON-REGISTER-CLOCK-PERIOD") == 1);
}

TEST_CASE("A conflicting generated period cannot verify its own or a following clock's phase relation",
          "[clock][constraints]") {
    const auto result = analyze(R"(
        module top(input clk, d, output reg q, r);
          reg first = 0, second = 0;
          always @(posedge clk) first <= ~first;
          always @(posedge first) begin q <= d; second <= ~second; end
          always @(posedge second) r <= q;
        endmodule
    )", R"(
        create_clock -name Base -period 20 [get_ports clk]
        create_generated_clock -name First -source [get_ports clk] -divide_by 1 [get_pins first_reg/Q]
        create_generated_clock -name Second -source [get_pins second_reg/C] -divide_by 2 [get_pins second_reg/Q]
    )");
    CHECK(result.countCode("CON-REGISTER-CLOCK-PERIOD") == 1);
    CHECK(result.clock("First").periodNs == 20.0);
    CHECK(result.clock("Second").periodNs == 40.0);
    CHECK(result.clock("Second").master == result.id("First"));
    CHECK_FALSE(result.model->verifiedPeriod(result.id("First")));
    CHECK_FALSE(result.model->verifiedPeriod(result.id("Second")));
    CHECK(result.model->verifiedPeriod(result.id("Base")) == 20.0);
    CHECK(result.rel("Base", "First") == ClockRelation::Unknown);
    CHECK(result.rel("First", "Second") == ClockRelation::Unknown);
    CHECK_FALSE(result.model->permitsSyncInference(result.id("Base"), result.id("Second")));
    CHECK(result.model->reason(result.id("Base"), result.id("Second")).find("conflicts with its register capture rate")
          != std::string::npos);
}

TEST_CASE("A missing capture period makes separate register-output declarations nominal", "[clock][constraints]") {
    constexpr std::string_view rtl = R"(
        module top(input clk, output reg second = 0);
          reg first = 0;
          always @(posedge clk) first <= ~first;
          always @(posedge first) second <= ~second;
        endmodule
    )";
    const std::string outputs = R"(
        create_clock -name First -period 40 [get_pins first_reg/Q]
        create_clock -name Second -period 80 [get_pins second_reg/Q]
    )";
    const auto pending = analyze(rtl, outputs);
    CHECK(pending.clock("First").periodNs == 40.0);
    CHECK(pending.clock("Second").periodNs == 80.0);
    CHECK_FALSE(pending.model->verifiedPeriod(pending.id("First")));
    CHECK_FALSE(pending.model->verifiedPeriod(pending.id("Second")));
    CHECK_FALSE(pending.model->permitsSyncInference(pending.id("First"), pending.id("Second")));
    CHECK(pending.countCode("CON-REGISTER-CAPTURE-PERIOD") == 2);

    const auto resolved = analyze(rtl, outputs + "\ncreate_clock -name Base -period 20 [get_ports clk]\n");
    CHECK(resolved.model->verifiedPeriod(resolved.id("First")) == 40.0);
    CHECK(resolved.model->verifiedPeriod(resolved.id("Second")) == 80.0);
    CHECK(resolved.countCode("CON-REGISTER-CAPTURE-PERIOD") == 0);
}

TEST_CASE("Register clock-period checks require an ordinary register with a verified periodic input",
          "[clock][constraints]") {
    const auto r = analyze(R"(
        module top(input ref_clk, unknown_clk, reset_n, gate,
                   output reg asynchronously_controlled = 0, unknown_capture = 0, gated_capture = 0,
                   output reg divided = 0);
          wire gated_ref = ref_clk & gate;
          always @(posedge ref_clk or negedge reset_n)
            if (!reset_n) asynchronously_controlled <= 0;
            else asynchronously_controlled <= ~asynchronously_controlled;
          always @(posedge unknown_clk) unknown_capture <= ~unknown_capture;
          always @(posedge gated_ref) gated_capture <= ~gated_capture;
          always @(negedge ref_clk) divided <= ~divided;
        endmodule
    )", R"(
        create_clock -name reference -period 20 [get_ports ref_clk]
        create_clock -name async_output -period 10 [get_ports asynchronously_controlled]
        create_clock -name unknown_output -period 10 [get_ports unknown_capture]
        create_clock -name gated_output -period 10 [get_ports gated_capture]
        create_generated_clock -name overclocked -source [get_ports ref_clk] -divide_by 1 [get_ports divided]
    )");
    CHECK(r.countCode("CON-REGISTER-CLOCK-PERIOD") == 1);
    const auto warning = std::ranges::find(r.diags, "CON-REGISTER-CLOCK-PERIOD", &Diagnostic::code);
    REQUIRE(warning != r.diags.end());
    CHECK(warning->message.find("'overclocked' is constrained to 20 ns") != std::string::npos);
    CHECK(r.clock("overclocked").periodNs == 20.0);
}

TEST_CASE("Clock groups apply to derived clocks through their master", "[clock][relation][constraints]") {
    auto r = analyze("module top(input clk_a, input clk_b, input d, output reg q, output reg qb);\n"
                     "  reg div = 1'b0;\n"
                     "  always @(posedge clk_a) div <= ~div;\n"
                     "  always @(posedge div) q <= d;\n"
                     "  always @(posedge clk_b) qb <= q;\n"
                     "endmodule\n",
                     "set_clock_groups -asynchronous -group clk_a -group clk_b\n");
    CHECK(r.rel("top.div", "clk_b") == ClockRelation::Asynchronous);
    CHECK(r.model->reason(r.id("top.div"), r.id("clk_b")).find("via master clock 'clk_a'") != std::string::npos);
}

TEST_CASE("Two clocks generated from the same source are synchronous", "[clock][relation]") {
    auto r = analyze("module top(input clk, input d, output reg q1, output reg q2);\n"
                     "  reg d2 = 1'b0;\n"
                     "  reg [1:0] d4 = 2'b00;\n"
                     "  always @(posedge clk) begin d2 <= ~d2; d4 <= d4 + 2'd1; end\n"
                     "  always @(posedge d2) q1 <= d;\n"
                     "  always @(posedge d4[1]) q2 <= q1;\n"
                     "endmodule\n");
    CHECK(r.rel("top.d2", "top.d4[1]") == ClockRelation::Synchronous);
    CHECK(r.model->reason(r.id("top.d2"), r.id("top.d4[1]")).find("both are derived from 'clk'") != std::string::npos);
}

TEST_CASE("Clock on an internal net defined by create_clock", "[clock][constraints]") {
    auto r = analyze("module top(input osc, input d, output reg q);\n"
                     "  wire pll_out = ~osc;\n"
                     "  always @(posedge pll_out) q <= d;\n"
                     "endmodule\n",
                     "create_clock -name pll -period 2.5 [get_nets pll_out]\n");
    CHECK(r.clockName("top.q") == "pll");
    CHECK(r.reg("top.q").clocks[0].edge == ir::Edge::Pos); // tracing stopped at the constrained net
    CHECK(r.model->clocks.size() == 1);
}

TEST_CASE("Constant and undriven clocks", "[clock][unresolved]") {
    auto r = analyze("module top(input d, output reg q1, output reg q2);\n"
                     "  wire nc;\n"
                     "  always @(posedge 1'b0) q1 <= d;\n"
                     "  always @(posedge nc) q2 <= d;\n"
                     "endmodule\n");
    CHECK(r.reg("top.q1").status == ClockStatus::Constant);
    CHECK(r.reg("top.q2").status == ClockStatus::Unresolved);
    CHECK(r.reg("top.q2").reason.find("undriven") != std::string::npos);
    CHECK(r.countCode("CLK-CONSTANT") == 1);
    CHECK(r.countCode("CLK-UNRESOLVED") == 1);
    CHECK(r.model->unresolvedRegisters() == 2);
}

TEST_CASE("Ambiguous gating is reported instead of guessed", "[clock][unresolved]") {
    // Neither input is used as a clock elsewhere nor named like a clock.
    auto r = analyze("module top(input a, input b, input d, output reg q);\n"
                     "  wire g = a & b;\n"
                     "  always @(posedge g) q <= d;\n"
                     "endmodule\n");
    CHECK(r.reg("top.q").status == ClockStatus::Unresolved);
    CHECK(r.reg("top.q").reason.find("cannot tell which input") != std::string::npos);
}

TEST_CASE("Clock name heuristic breaks gating ties between inputs", "[clock][gating]") {
    auto r = analyze("module top(input sys_clk, input enable, input d, output reg q);\n"
                     "  always @(posedge (sys_clk | enable)) q <= d;\n"
                     "endmodule\n");
    const auto& gate = r.clock(r.clockName("top.q"));
    CHECK(gate.kind == ClockKind::Gated);
    CHECK(r.model->clock(gate.master).name == "sys_clk");
    CHECK(r.reg("top.q").gated);
}

TEST_CASE("Clock through arithmetic logic is unresolved", "[clock][unresolved]") {
    auto r = analyze("module top(input [1:0] c, input d, output reg q);\n"
                     "  wire k = (c + 2'd1) == 2'd0;\n"
                     "  always @(posedge k) q <= d;\n"
                     "endmodule\n");
    CHECK(r.reg("top.q").status == ClockStatus::Unresolved);
    CHECK(r.reg("top.q").reason.find("'eq' logic") != std::string::npos);
}

TEST_CASE("Self-clocked register does not loop forever", "[clock][unresolved]") {
    auto r = analyze("module top(input d, output reg t);\n"
                     "  always @(posedge t) t <= ~t;\n"
                     "endmodule\n");
    // t clocks itself: a divider clock whose master cannot be found.
    CHECK(r.countCode("CLK-UNRESOLVED") >= 1);
}

TEST_CASE("Async FIFO example with its XDC", "[clock][example]") {
    ClockRun run;
    const auto dir = test::examplesDir() / "async_fifo";
    frontend::FrontendInput in;
    for (const char* f : {"rtl/fifomem.v", "rtl/sync_r2w.v", "rtl/sync_w2r.v", "rtl/rptr_empty.v", "rtl/wptr_full.v",
                          "rtl/afifo.v"})
        in.sourceFiles.push_back(dir / f);
    in.top = "afifo";
    CollectingDiagnosticSink sink;
    auto out = frontend::makeSlangFrontend()->elaborate(in, sink);
    REQUIRE(out.ok());
    run.built.design = out.value().design;
    run.view = std::make_unique<graph::DesignView>(*run.built.design);
    constraints::DesignObjectResolver resolver(*run.view);
    REQUIRE(constraints::readSdcFile(dir / "constraints" / "afifo.xdc", resolver, run.cons, sink));
    run.model = analyzeClocks(*run.view, run.cons, sink);
    run.diags = sink.take();

    CHECK(run.countCode("CON-UNMATCHED") == 0);
    CHECK(run.clock("wclk").registers() == 6);
    CHECK(run.clock("rclk").registers() == 5);
    CHECK(run.clockName("afifo.u_sync_r2w.wq2_rptr") == "wclk");
    CHECK(run.clockName("afifo.u_sync_w2r.rq2_wptr") == "rclk");
    CHECK(run.rel("wclk", "rclk") == ClockRelation::Asynchronous);
    CHECK(run.model->unresolvedRegisters() == 0);
}

TEST_CASE("Constraint checks: clock group mistakes", "[clock][constraints][checks]") {
    const char* design = "module top(input clk_a, input clk_b, input d, output reg q1, output reg q2);\n"
                         "  reg div = 1'b0;\n"
                         "  always @(posedge clk_a) div <= ~div;\n"
                         "  always @(posedge div) q1 <= d;\n"
                         "  always @(posedge clk_b) q2 <= q1;\n"
                         "endmodule\n";
    auto r = analyze(design,
                     "create_clock -name clk_a -period 10 [get_ports clk_a]\n"
                     "create_clock -name clk_b -period 7 [get_ports clk_b]\n"
                     "create_generated_clock -name half -source [get_pins div_reg/C] -divide_by 2 [get_pins div_reg/Q]\n"
                     "set_clock_groups -asynchronous -group clk_a\n"                        // single group
                     "set_clock_groups -asynchronous -group {clk_a clk_b} -group clk_b\n"   // clk_b twice
                     "set_clock_groups -asynchronous -group clk_a -group half\n");          // half derives from clk_a
    CHECK(r.countCode("CON-GROUP-SINGLE") == 1);
    CHECK(r.countCode("CON-GROUP-OVERLAP") == 1);
    CHECK(r.countCode("CON-GROUP-RELATED") == 1);
    // negative: a correct group declaration triggers none of them
    auto ok = analyze(design,
                      "create_clock -name clk_a -period 10 [get_ports clk_a]\n"
                      "create_clock -name clk_b -period 7 [get_ports clk_b]\n"
                      "set_clock_groups -asynchronous -group [get_clocks -include_generated_clocks clk_a] "
                      "-group clk_b\n");
    CHECK(ok.countCode("CON-GROUP-SINGLE") == 0);
    CHECK(ok.countCode("CON-GROUP-OVERLAP") == 0);
    CHECK(ok.countCode("CON-GROUP-RELATED") == 0);
}

TEST_CASE("Generated clock selection includes descendants of the selected clock only", "[clock][constraints]") {
    constexpr auto design = R"(
module top(input clk, d, output reg q);
    reg div = 0, div2 = 0, sibling = 0;
    always @(posedge clk) begin
        div <= ~div;
        sibling <= ~sibling;
    end
    always @(posedge div) div2 <= ~div2;
    always @(posedge div2) q <= d;
endmodule
)";
    const std::string clocks = R"(
create_clock -name A -period 10 [get_ports clk]
create_generated_clock -name B -source [get_ports clk] -divide_by 2 [get_nets div]
create_generated_clock -name C -source [get_nets div] -divide_by 2 [get_nets div2]
create_generated_clock -name S -source [get_ports clk] -divide_by 2 [get_nets sibling]
)";
    using clock::ClockRelation;
    const auto subtree = analyze(design, clocks +
        "set_false_path -from [get_clocks -include_generated_clocks -of_objects [get_nets div]] -to [get_clocks A]\n"
        "set_false_path -setup -rise_from [get_clocks -include_generated_clocks B] -fall_to [get_clocks S]\n"
        "set_input_delay -clock [get_clocks -include_generated_clocks C] 0 [get_ports d]\n");
    CHECK(subtree.countCode("CON-UNMATCHED") == 0);
    CHECK(subtree.rel("B", "A") == ClockRelation::Asynchronous);
    CHECK(subtree.rel("C", "A") == ClockRelation::Asynchronous);
    CHECK(subtree.rel("A", "C") == ClockRelation::Synchronous);
    CHECK(subtree.rel("S", "A") == ClockRelation::Synchronous);
    const auto exceptionSources = subtree.model->relationSources(subtree.id("C"), subtree.id("A"));
    REQUIRE(exceptionSources.size() == 1);
    CHECK(exceptionSources.front() == subtree.cons.clockExceptions.front().loc);
    const auto reverseSources = subtree.model->relationSources(subtree.id("A"), subtree.id("C"));
    REQUIRE(reverseSources.size() == 1);
    CHECK(reverseSources.front() == subtree.clock("C").definedAt);
    REQUIRE(subtree.model->pathExceptionClocks.size() == 1);
    const auto& [from, to] = subtree.model->pathExceptionClocks.front();
    CHECK(from == std::vector<ClockId>{subtree.id("B"), subtree.id("C")});
    CHECK(to == std::vector<ClockId>{subtree.id("S")});
    REQUIRE(subtree.model->inputDelayClocks.size() == 1);
    CHECK(subtree.model->inputDelayClocks.front() == ClockEdge{subtree.id("C"), ir::Edge::Pos});

    const auto overlap = analyze(design, clocks +
        "set_clock_groups -asynchronous -group [get_clocks -include_generated_clocks B] -group C\n");
    CHECK(overlap.countCode("CON-GROUP-OVERLAP") == 1);
    CHECK(overlap.countCode("CON-GROUP-RELATED") == 0);
    CHECK(overlap.rel("B", "C") == ClockRelation::Synchronous);

    const auto conflict = analyze(design, clocks +
        "set_clock_groups -asynchronous -group B -group S\n"
        "set_clock_groups -logically_exclusive -group [get_clocks -include_generated_clocks B] -group S\n");
    CHECK(conflict.rel("B", "S") == ClockRelation::Unknown);
    CHECK(conflict.rel("S", "C") == ClockRelation::Unknown);
    CHECK(conflict.model->hasGroupConflict(conflict.id("C"), conflict.id("S")));
    const auto conflictSources = conflict.model->relationSources(conflict.id("S"), conflict.id("C"));
    REQUIRE(conflictSources.size() == 2);
    CHECK(conflictSources[0] == conflict.cons.groups[0].loc);
    CHECK(conflictSources[1] == conflict.cons.groups[1].loc);
    CHECK(conflict.rel("A", "S") == ClockRelation::Synchronous);
    REQUIRE(conflict.countCode("CON-GROUP-CONFLICT") == 1);
    const auto detail = std::ranges::find(conflict.diags, "CON-GROUP-CONFLICT", &Diagnostic::code);
    CHECK(detail->message.find("2 clock pairs") != std::string::npos);
    REQUIRE(detail->notes.size() == 4);
    CHECK(detail->notes[0].starts_with("set_clock_groups -asynchronous"));
    CHECK(detail->notes[1].starts_with("set_clock_groups -logically_exclusive"));
}

TEST_CASE("set_clock_groups with get_clocks -of_objects", "[clock][constraints]") {
    // microwatt arty_a7.xdc: -group [get_clocks -include_generated_clocks -of [get_nets system_clk]]
    const char* design = "module top(input clk_a, input clk_b, input d, output reg q1, output reg q2, output reg q3);\n"
                         "  reg div = 1'b0;\n"
                         "  wire system_clk = div;\n"
                         "  always @(posedge clk_a) div <= ~div;\n"
                         "  always @(posedge system_clk) q1 <= d;\n"
                         "  always @(posedge clk_b) q2 <= q1;\n"
                         "  always @(posedge clk_a) q3 <= q2;\n"
                         "endmodule\n";
    const char* clocks = "create_clock -name clk_a -period 10 [get_ports clk_a]\n"
                         "create_clock -name clk_b -period 7 [get_ports clk_b]\n";
    auto r = analyze(design, std::string(clocks) +
                                 "set_clock_groups -group [get_clocks -include_generated_clocks -of [get_nets system_clk]] "
                                 "-group [get_clocks -of_objects [get_ports clk_b]] -asynchronous\n");
    CHECK(r.countCode("CON-UNKNOWN-OPTION") == 0);
    CHECK(r.countCode("CON-UNSUPPORTED-OPTION") == 0);
    CHECK(r.countCode("CON-UNMATCHED") == 0);
    CHECK(r.rel("top.div", "clk_b") == ClockRelation::Asynchronous);
    // only the divider's family is named: clk_a itself stays unrelated to clk_b
    CHECK(r.rel("clk_a", "clk_b") == ClockRelation::Unknown);

    // negative: a net that carries no clock matches nothing
    auto n = analyze(design, std::string(clocks) +
                                 "set_clock_groups -asynchronous -group [get_clocks -of_objects [get_nets d]] -group clk_b\n");
    CHECK(n.countCode("CON-UNMATCHED") == 1);
    CHECK(n.rel("top.div", "clk_b") == ClockRelation::Unknown);
    // get_ports -of_objects: the port on the net
    auto p = analyze(design, std::string(clocks) + "set_input_delay -clock clk_a 1 [get_ports -of_objects [get_nets d]]\n");
    CHECK(p.countCode("CON-UNSUPPORTED-OPTION") == 0);
    CHECK(p.countCode("CON-UNMATCHED") == 0);
}

TEST_CASE("get_clocks -of_objects on another name of a clock net (an instance pin)", "[clock][constraints]") {
    // SURF Pgp3Gtx7IpWrapper: get_pins .../gt0_rxoutclk_out names the IP's output pin; the
    // registers are clocked through the parent's net connected to it
    const char* design = "module sub(input ci, output co);\n  assign co = ci;\nendmodule\n"
                         "module top(input clk_a, input clk_b, input d, output reg q1, output reg q2);\n"
                         "  wire c1;\n  sub u (.ci(clk_a), .co(c1));\n  wire c2 = c1;\n"
                         "  always @(posedge c2) q1 <= d;\n"
                         "  always @(posedge clk_b) q2 <= q1;\n"
                         "endmodule\n";
    const char* clocks = "create_clock -name clk_a -period 10 [get_ports clk_a]\n"
                         "create_clock -name clk_b -period 7 [get_ports clk_b]\n";
    auto r = analyze(design, std::string(clocks) +
                                 "set_clock_groups -asynchronous -group [get_clocks -of_objects [get_pins u/co]] "
                                 "-group clk_b\n");
    CHECK(r.countCode("CON-UNMATCHED") == 0);
    CHECK(r.rel("clk_a", "clk_b") == ClockRelation::Asynchronous);
    // negative: a data net driven by a register names no clock, also through an alias
    std::string withAlias = design;
    withAlias.replace(withAlias.rfind("endmodule"), 9, "  wire q1_alias = q1;\nendmodule");
    auto n = analyze(withAlias,
                     std::string(clocks) +
                         "set_clock_groups -asynchronous -group [get_clocks -of_objects [get_nets q1_alias]] -group clk_b\n");
    CHECK(n.countCode("CON-UNMATCHED") == 1);
    CHECK(n.rel("clk_a", "clk_b") == ClockRelation::Unknown);
}

TEST_CASE("Clock-level false paths and datapath-only max delays declare asynchronous pairs", "[clock][constraints]") {
    const std::string clocks = "create_clock -name clk_a -period 10 [get_ports clk_a]\n"
                               "create_clock -name clk_b -period 7 [get_ports clk_b]\n";
    auto fp = analyze(kTwoClocks, clocks + "set_false_path -from [get_clocks clk_a] -to [get_clocks clk_b]\n");
    CHECK(fp.rel("clk_a", "clk_b") == ClockRelation::Asynchronous);
    CHECK(fp.rel("clk_b", "clk_a") == ClockRelation::Unknown);
    CHECK(fp.countCode("CLK-RELATION-UNKNOWN") == 1);
    CHECK(fp.model->reason(fp.id("clk_a"), fp.id("clk_b")).find("set_false_path -from clk_a -to clk_b") !=
          std::string::npos);
    auto md = analyze(kTwoClocks, clocks + "set_max_delay -datapath_only -from [get_clocks -of_objects [get_ports clk_b]] "
                                           "-to [get_clocks clk_a] 5.0\n");
    CHECK(md.rel("clk_b", "clk_a") == ClockRelation::Asynchronous);
    CHECK(md.rel("clk_a", "clk_b") == ClockRelation::Unknown);
    // negative: a max delay that is not datapath-only, and register-level exceptions, relate nothing
    auto plain = analyze(kTwoClocks, clocks + "set_max_delay -from [get_clocks clk_a] -to [get_clocks clk_b] 5.0\n"
                                              "set_false_path -from [get_pins qa_reg/C] -to [get_pins qb_reg/D]\n");
    CHECK(plain.rel("clk_a", "clk_b") == ClockRelation::Unknown);
}

TEST_CASE("A single clock group is asynchronous to all other clocks (Quartus-style SDC)", "[clock][constraints]") {
    const char* design = "module top(input clk_a, input clk_b, input clk_c, input d, output reg q1, output reg q2, output reg q3);\n"
                         "  always @(posedge clk_a) q1 <= d;\n"
                         "  always @(posedge clk_b) q2 <= q1;\n"
                         "  always @(posedge clk_c) q3 <= q2;\n"
                         "endmodule\n";
    const std::string clocks = "create_clock -name clk_a -period 10 [get_ports clk_a]\n"
                               "create_clock -name clk_b -period 7 [get_ports clk_b]\n"
                               "create_clock -name clk_c -period 5 [get_ports clk_c]\n";
    auto r = analyze(design, clocks + "set_clock_groups -asynchronous -group [get_clocks {clk_a}]\n");
    CHECK(r.rel("clk_a", "clk_b") == ClockRelation::Asynchronous);
    CHECK(r.rel("clk_a", "clk_c") == ClockRelation::Asynchronous);
    CHECK(r.rel("clk_b", "clk_c") == ClockRelation::Unknown); // both outside the group: not related by it
    CHECK(r.countCode("CON-GROUP-SINGLE") == 1);
    CHECK(std::ranges::none_of(r.diags, [](const Diagnostic& d) { return d.code == "CON-GROUP-SINGLE" && d.severity != Severity::Info; }));
    // one group per clock, as the verilog-ethernet Intel examples write it
    auto each = analyze(design, clocks + "set_clock_groups -asynchronous -group [get_clocks {clk_a}]\n"
                                         "set_clock_groups -asynchronous -group [get_clocks {clk_b}]\n"
                                         "set_clock_groups -asynchronous -group [get_clocks {clk_c}]\n");
    CHECK(each.rel("clk_b", "clk_c") == ClockRelation::Asynchronous);
}

TEST_CASE("A strobe register gated by an inverted enable register of its domain", "[clock][gated]") {
    // nestang dualshock_controller.v: assign O_RXWT = ~psSEL & RXWT; always @(negedge W_RXWT) ...
    auto r = analyze("module top(input clk, input d, input sel_in, output reg q, output reg p);\n"
                     "  reg strobe = 0, sel = 1, other = 0, other2 = 0;\n"
                     "  always @(posedge clk) begin strobe <= d; sel <= sel_in; other <= ~d; other2 <= sel_in; end\n"
                     "  wire wt = ~sel & strobe;\n"
                     "  always @(negedge wt) q <= d;\n"
                     // negative: two registers, neither inverted: still undecided
                     "  wire both = other & other2;\n"
                     "  always @(posedge both) p <= d;\n"
                     "endmodule\n");
    CHECK(r.reg("top.q").status == ClockStatus::Resolved);
    CHECK(r.clockName("top.q") == "top.strobe");
    CHECK(r.clock("top.strobe").kind == ClockKind::Divider);
    CHECK(r.reg("top.p").status != ClockStatus::Resolved);
}

TEST_CASE("A clock-level false path between two outputs of one PLL makes them asynchronous", "[clock][constraints]") {
    // f32c ulx3s_fer.lpf: BLOCK PATH FROM CLKNET "clk_90m" TO CLKNET "pixclk" (both from one EHXPLLL);
    // ao486_MiSTer ao486.sdc: set_false_path between the CPU and the VGA PLL clocks
    const char* design = "module top(input clk, input d, output reg q1, output reg q2, output reg q3);\n"
                         "  reg c2 = 0, c4 = 0;\n"
                         "  always @(posedge clk) c2 <= ~c2;\n"
                         "  always @(posedge c2) c4 <= ~c4;\n"
                         "  always @(posedge c2) q1 <= d;\n"
                         "  always @(posedge c4) q2 <= q1;\n"
                         "  always @(posedge clk) q3 <= q2;\n"
                         "endmodule\n";
    auto r = analyze(design, "create_clock -name clk -period 10 [get_ports clk]\n"
                             "set_false_path -from [get_clocks -of_objects [get_nets c2]] -to [get_clocks -of_objects [get_nets c4]]\n");
    CHECK(r.rel("top.c2", "top.c4") == ClockRelation::Asynchronous);
    CHECK(r.rel("top.c4", "top.c2") == ClockRelation::Synchronous);
    CHECK(r.model->reason(r.id("top.c2"), r.id("top.c4")).find("not timed") != std::string::npos);
    // negative: the other pairs stay synchronous; a register-level false path relates nothing
    CHECK(r.rel("clk", "top.c4") == ClockRelation::Synchronous);
    auto reg = analyze(design, "create_clock -name clk -period 10 [get_ports clk]\n"
                               "set_false_path -from [get_pins q1_reg/C] -to [get_pins q2_reg/D]\n");
    CHECK(reg.rel("top.c2", "top.c4") == ClockRelation::Synchronous);
}
