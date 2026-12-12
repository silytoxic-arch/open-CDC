#include "CdcTestUtil.h"
#include <catch2/generators/catch_generators.hpp>

using namespace opencdc;
using namespace opencdc::cdc;
using namespace opencdc::test::cdc;

namespace {

constexpr const char* kTwoFlop = "module top(input clk_a, input clk_b, input d, output y);\n"
                                 "  reg a, s1, s2;\n"
                                 "  always @(posedge clk_a) a <= d;\n"
                                 "  always @(posedge clk_b) begin s1 <= a; s2 <= s1; end\n"
                                 "  assign y = s2;\n"
                                 "endmodule\n";

} // namespace

// ---------------------------------------------------------------------------
// Sequential dependency graph
// ---------------------------------------------------------------------------

TEST_CASE("SeqGraph: direct, inverted, logic and select sources", "[cdc][seqgraph]") {
    auto b = test::buildDesign("module top(input clk, input s, input [3:0] i, output reg [3:0] q, output reg n,\n"
                               "           output reg m, output reg [1:0] w);\n"
                               "  reg [3:0] a; reg c;\n"
                               "  always @(posedge clk) begin\n"
                               "    a <= i; c <= s;\n"
                               "    q <= a;            // direct, bit by bit\n"
                               "    n <= ~c;           // inverted\n"
                               "    m <= a[0] & a[1];  // logic\n"
                               "    w <= c ? a[1:0] : a[3:2]; // select\n"
                               "  end\n"
                               "endmodule\n",
                               "top");
    graph::DesignView view(*b.design);
    CollectingDiagnosticSink sink;
    SeqGraph sg(view, sink);
    auto regOf = [&](std::string_view name) {
        auto [inst, r] = test::findRegister(*b.design, name);
        return view.globalRegister(inst, r);
    };
    const auto a = SeqGraph::registerNode(regOf("top.a"));
    const auto c = SeqGraph::registerNode(regOf("top.c"));

    auto q = sg.pinBits(regOf("top.q"), Pin::Data);
    REQUIRE(q.size() == 4);
    CHECK(q[2].directNode == a);
    CHECK(q[2].directBit == 2);
    CHECK_FALSE(q[2].directInverted);

    auto n = sg.pinBits(regOf("top.n"), Pin::Data);
    CHECK(n[0].directNode == c);
    CHECK(n[0].directInverted);

    auto m = sg.pinBits(regOf("top.m"), Pin::Data);
    CHECK_FALSE(m[0].isDirect());
    ConeEntry scratch;
    auto mc = sg.entries(m[0], scratch);
    REQUIRE(mc.size() == 1);
    CHECK(mc[0].node == a);
    CHECK(mc[0].lo == 0);
    CHECK(mc[0].hi == 1);
    CHECK((mc[0].flags & ConeEntry::kLogic) != 0);

    auto w = sg.pinBits(regOf("top.w"), Pin::Data);
    ConeEntry scratch2;
    auto wc = sg.entries(w[0], scratch2);
    REQUIRE(wc.size() == 2);
    const auto& sel = wc[0].node == c ? wc[0] : wc[1];
    CHECK(sel.node == c);
    CHECK((sel.flags & ConeEntry::kSelect) != 0);

    auto consumers = sg.consumersOf({c});
    // n (direct, inverted), and w[0..1] merged into one record: both bits
    // read c the same way through the mux select.
    REQUIRE(consumers[c].size() == 2);
    const auto& wRec = consumers[c][0].reg == regOf("top.w") ? consumers[c][0] : consumers[c][1];
    CHECK(wRec.bit == 0);
    CHECK(wRec.bitEnd == 1);
    CHECK_FALSE(wRec.direct);
}

TEST_CASE("SeqGraph: an asserted synchronous load uses its reset value", "[cdc][seqgraph]") {
    const auto built = test::buildDesign(R"(
        module top(input clk, normal_data, reset_data, output reg q);
            wire zero = 1'b0;
            wire stopped = clk & zero;
            reg force_reset = 1'b1;
            always @(posedge stopped) force_reset <= normal_data;
            always @(posedge clk) begin
                if (force_reset) q <= 1'b0;
                else if (zero) q <= normal_data;
            end
        endmodule
    )", "top");
    ir::Design design = *built.design;
    const auto [inst, index] = test::findRegister(design, "top.q");
    auto& body = design.body(design.instance(inst).body);
    auto& reg = body.registers[index];
    REQUIRE(reg.syncReset);
    REQUIRE(reg.enable);
    const auto resetData = body.findNet("reset_data");
    REQUIRE(resetData);
    reg.syncReset->value = body.netSig(*resetData);

    graph::DesignView view(design);
    CollectingDiagnosticSink sink;
    const auto clocks = clock::analyzeClocks(view, {}, sink);
    SeqGraph sg(view, sink, nullptr, {}, clocks.get());
    const auto global = view.globalRegister(inst, index);
    const auto data = sg.pinBits(global, Pin::Data);
    REQUIRE(data.size() == 1);
    REQUIRE(data.front().isDirect());
    CHECK(sg.nodes()[data.front().directNode].name == "top.reset_data");
    CHECK(sg.pinBits(global, Pin::Enable).empty());
    CHECK(sg.dataSignal(global) == body.netSig(*resetData));
}

TEST_CASE("SeqGraph: consumers of a wide array register are merged runs", "[cdc][seqgraph]") {
    // a RAM's array register: its data bits share the sources of the wide write logic;
    // consumersOf() takes such a run in one pass (Atari800_MiSTer: 9M register bits)
    auto b = test::buildDesign("module top(input clk, input [9:0] a, input [7:0] d, input we, output reg [7:0] q,\n"
                               "           output reg [3:0] t);\n"
                               "  reg [7:0] src_d; reg [9:0] src_a; reg src_we;\n"
                               "  always @(posedge clk) begin src_d <= d; src_a <= a; src_we <= we; end\n"
                               "  reg [7:0] mem [0:1023];\n"
                               "  always @(posedge clk) begin if (src_we) mem[src_a] <= src_d; q <= mem[a]; end\n"
                               // direct bits next to each other: one record per bit
                               "  always @(posedge clk) t <= src_d[3:0];\n"
                               "endmodule\n",
                               "top");
    graph::DesignView view(*b.design);
    CollectingDiagnosticSink sink;
    SeqGraph sg(view, sink);
    auto regOf = [&](std::string_view name) {
        auto [inst, r] = test::findRegister(*b.design, name);
        return view.globalRegister(inst, r);
    };
    const auto srcD = SeqGraph::registerNode(regOf("top.src_d"));
    auto consumers = sg.consumersOf({srcD});
    const auto& list = consumers[srcD];
    std::size_t memRecords = 0, memBits = 0, tRecords = 0;
    for (const auto& c : list) {
        if (c.reg == regOf("top.mem")) {
            ++memRecords;
            memBits += c.bitEnd - c.bit + 1;
            CHECK_FALSE(c.direct);
        }
        if (c.reg == regOf("top.t")) {
            ++tRecords;
            CHECK(c.direct);
            CHECK(c.bit == c.bitEnd);
        }
    }
    // All 8192 bits of the array are still summarized as a single consumer run.
    CHECK(memRecords == 1);
    CHECK(memBits == 8192);
    // negative: direct connections are never merged
    CHECK(tRecords == 4);
}

TEST_CASE("SeqGraph: registers that hold at most one set bit", "[cdc][seqgraph][CDC-005]") {
    auto b = test::buildDesign(
        "module top(input clk, input clk2, input [1:0] op, input [1:0] raw, input [1:0] idx, output [76:0] y);\n"
        "  reg [3:0] fsm = 4'b0001;  // constants and hold\n"
        "  always @(posedge clk) case (op) 2'd1: fsm <= 4'b0010; 2'd2: fsm <= 4'b0100; default: ; endcase\n"
        "  reg [3:0] ring = 4'b0001; // rotation\n"
        "  always @(posedge clk) if (op[0]) ring <= {ring[2:0], ring[3]};\n"
        "  reg [3:0] shift = 4'b1000; // shift with zero fill\n"
        "  always @(posedge clk) shift <= op[1] ? 4'b1000 : {1'b0, shift[3:1]};\n"
        "  reg [3:0] dec = 0;         // decoder\n"
        "  always @(posedge clk) dec <= 4'd1 << idx;\n"
        "  reg [3:0] dec2 = 0;        // arithmetic shift of a positive value\n"
        "  always @(posedge clk) dec2 <= $signed(4'sb0100) >>> idx;\n"
        "  reg [3:0] ins = 0; reg [3:0] n;  // zeros with one bit set\n"
        "  always @* begin n = 4'b0000; n[idx] = 1'b1; end\n"
        "  always @(posedge clk) ins <= n;\n"
        "  reg [3:0] cp = 0;          // copy of a one-hot register, same clock\n"
        "  always @(posedge clk) cp <= ring;\n"
        "  reg [3:0] ring2 = 4'b0001; // ring through a second register\n"
        "  reg [3:0] mid = 4'b0000;\n"
        "  always @(posedge clk) begin mid <= ring2; ring2 <= {mid[2:0], mid[3]}; end\n"
        // not one-hot
        "  reg [3:0] data = 0;        // input data\n"
        "  always @(posedge clk) data <= {raw, raw};\n"
        "  reg [3:0] two = 4'b0001;   // a constant with two bits set\n"
        "  always @(posedge clk) if (op[0]) two <= 4'b0011;\n"
        "  reg [3:0] dup = 4'b0001;   // a bit used twice\n"
        "  always @(posedge clk) dup <= {dup[0], dup[0], 2'b00};\n"
        "  reg [3:0] fill = 4'b0001;  // shift filling with ones\n"
        "  always @(posedge clk) fill <= {1'b1, fill[3:1]};\n"
        "  reg [3:0] decw = 0;        // decoding a value with two bits set\n"
        "  always @(posedge clk) decw <= 4'd3 << idx;\n"
        "  reg [3:0] neg = 0;         // arithmetic shift of a negative value\n"
        "  always @(posedge clk) neg <= $signed(4'sb1000) >>> idx;\n"
        "  reg [3:0] ins1 = 0; reg [3:0] m;  // one bit set on top of a set bit\n"
        "  always @* begin m = 4'b0001; m[idx] = 1'b1; end\n"
        "  always @(posedge clk) ins1 <= m;\n"
        "  reg [3:0] oc = 0;          // copy of a one-hot register of another clock\n"
        "  always @(posedge clk2) oc <= ring;\n"
        "  reg [3:0] rst2 = 4'b0011;  // power-up value with two bits set\n"
        "  always @(posedge clk) rst2 <= op[0] ? 4'b0001 : rst2;\n"
        "  reg bit1 = 0;              // a single bit is not a one-hot vector\n"
        "  always @(posedge clk) bit1 <= op[0];\n"
        "  assign y = {fsm, ring, shift, dec, dec2, ins, cp, ring2, mid, data, two, dup, fill, decw, neg, ins1, oc,\n"
        "              rst2, bit1};\n"
        "endmodule\n",
        "top");
    graph::DesignView view(*b.design);
    CollectingDiagnosticSink sink;
    SeqGraph sg(view, sink);
    auto oneHot = [&](std::string_view name) {
        auto [inst, r] = test::findRegister(*b.design, name);
        return sg.atMostOneHot(view.globalRegister(inst, r));
    };
    for (const char* name : {"top.fsm", "top.ring", "top.shift", "top.dec", "top.dec2", "top.ins", "top.cp",
                             "top.ring2", "top.mid"}) {
        INFO(name);
        CHECK(oneHot(name));
    }
    for (const char* name : {"top.data", "top.two", "top.dup", "top.fill", "top.decw", "top.neg", "top.ins1",
                             "top.oc", "top.rst2", "top.bit1"}) {
        INFO(name);
        CHECK_FALSE(oneHot(name));
    }
}

TEST_CASE("SeqGraph cuts combinational loops", "[cdc][seqgraph]") {
    auto b = test::buildDesign("module top(input clk, input i, output reg q);\n"
                               "  wire x, y;\n"
                               "  assign x = y ^ i;\n"
                               "  assign y = x & i;\n"
                               "  always @(posedge clk) q <= x;\n"
                               "endmodule\n",
                               "top");
    graph::DesignView view(*b.design);
    CollectingDiagnosticSink sink;
    SeqGraph sg(view, sink);
    CHECK(sg.combLoops() >= 1);
    CHECK(std::ranges::any_of(sink.diagnostics(), [](const Diagnostic& d) { return d.code == "GR-COMB-LOOP"; }));
}

TEST_CASE("Loop cuts from register and output cones are kept in the same CDC result", "[cdc][seqgraph]") {
    const auto result = analyze(R"(
        module top(input clk, d, output a, output reg q);
            wire b, x, y;
            assign a = b ^ d;
            assign b = a & d;
            assign x = y ^ d;
            assign y = x | d;
            always @(posedge clk) q <= x;
        endmodule
    )", "create_clock -name sys -period 10 [get_ports clk]\n"
        "set_input_delay -clock sys 0 [get_ports d]\n"
        "set_output_delay -clock sys 0 [get_ports a]\n");
    REQUIRE(result.cdc->combinationalLoopCuts.size() == 2);
    CHECK(result.cdc->stats.combLoops == 2);
    CHECK(result.countCode("GR-COMB-LOOP") == 2);
    for (const auto& cut : result.cdc->combinationalLoopCuts)
        CHECK(cut.dependency.cellOrNet != cut.dependent.cellOrNet);
}

TEST_CASE("Separate bits of one bus can form independent alias cycles", "[cdc][seqgraph]") {
    const auto result = analyze(R"(
        module top(input clk, output reg [3:0] q);
            wire [1:0] a, b;
            assign a = b;
            assign b = a;
            always @(posedge clk) q <= {a, b};
        endmodule
    )", "create_clock -name sys -period 10 [get_ports clk]\n");
    REQUIRE(result.cdc->combinationalLoopCuts.size() == 2);
    CHECK(result.cdc->stats.combLoops == 2);
    CHECK(result.countCode("GR-COMB-LOOP") == 1);
}

// ---------------------------------------------------------------------------
// Crossing detection
// ---------------------------------------------------------------------------

TEST_CASE("No crossing within one clock, half-cycle or synchronous clocks", "[cdc][crossing]") {
    auto same = analyze("module top(input clk_a, input d, output reg q2);\n"
                        "  reg q1;\n"
                        "  always @(posedge clk_a) q1 <= d;\n"
                        "  always @(negedge clk_a) q2 <= q1;\n"
                        "endmodule\n",
                        "");
    CHECK(same.cdc->paths.empty());

    auto derived = analyze("module top(input clk_a, input d, output reg q);\n"
                           "  reg div = 1'b0; reg a;\n"
                           "  always @(posedge clk_a) begin div <= ~div; a <= d; end\n"
                           "  always @(posedge div) q <= a;\n"
                           "endmodule\n",
                           "");
    CHECK(derived.cdc->paths.empty());

    auto exclusive = analyze(kTwoFlop, "set_clock_groups -physically_exclusive -group clk_a -group clk_b\n");
    CHECK(exclusive.cdc->paths.empty());
}

TEST_CASE("A broken exclusive clock group cannot suppress CDC paths", "[cdc][constraints]") {
    constexpr std::string_view rtl = R"(
module top(input ca, cb, cc, d, output reg src, dst_b, dst_c);
always @(posedge ca) src <= d;
always @(posedge cb) dst_b <= src;
always @(posedge cc) dst_c <= src;
endmodule
)";
    const std::string clocks = "create_clock -name a -period 10 [get_ports ca]\n"
                               "create_clock -name b -period 12 [get_ports cb]\n"
                               "create_clock -name c -period 14 [get_ports cc]\n";
    const std::string group = "set_clock_groups -physically_exclusive -group [get_clocks a]";
    const auto broken = analyze(rtl, clocks + group + "\n  -group [get_clocks b]\n");
    CHECK(broken.countSeverity("CON-CLOCK-GROUP-CONTINUATION", Severity::Warning) == 1);
    CHECK(broken.countCode("CON-GROUP-SINGLE") == 0);
    REQUIRE(broken.cdc->paths.size() == 2);
    CHECK(broken.path("top.src", "top.dst_b").relation == clock::ClockRelation::Unknown);
    CHECK(broken.path("top.src", "top.dst_c").relation == clock::ClockRelation::Unknown);

    const auto fixed = analyze(rtl, clocks + group + " \\\n  -group [get_clocks b]\n");
    CHECK(fixed.countCode("CON-CLOCK-GROUP-CONTINUATION") == 0);
    REQUIRE(fixed.cdc->paths.size() == 1);
    CHECK(fixed.hasPath("top.src", "top.dst_c"));

    const auto single = analyze(rtl, clocks + group + "\n");
    CHECK(single.countCode("CON-GROUP-SINGLE") == 1);
    CHECK(single.cdc->paths.empty());
}

TEST_CASE("Crossings are found across the hierarchy with the full path", "[cdc][crossing]") {
    auto r = analyze("module src(input clk, input d, output reg q); always @(posedge clk) q <= d; endmodule\n"
                     "module dst(input clk, input d, input e, output reg q); always @(posedge clk) q <= d & e; endmodule\n"
                     "module top(input clk_a, input clk_b, input d, input e, output y);\n"
                     "  wire w;\n"
                     "  src u_s (.clk(clk_a), .d(d), .q(w));\n"
                     "  dst u_d (.clk(clk_b), .d(w), .e(e), .q(y));\n"
                     "endmodule\n");
    const auto& p = r.path("top.u_s.q", "top.u_d.q");
    CHECK(p.srcClockName == "clk_a");
    CHECK(p.dstClockName == "clk_b");
    CHECK(p.relation == clock::ClockRelation::Asynchronous);
    CHECK(p.throughLogic);
    CHECK(p.crossingSignal == "top.u_d.d");
    REQUIRE(p.steps.size() >= 4);
    CHECK(p.steps.front().name == "top.u_s.q");
    CHECK(p.steps.back().name == "top.u_d.q");
    CHECK(std::ranges::any_of(p.steps, [](const PathStep& s) { return s.name == "top.w"; }));
    CHECK(std::ranges::any_of(p.steps, [](const PathStep& s) { return s.kind == "logic:and"; }));
    CHECK(p.fingerprint.size() == 16);
}

TEST_CASE("Unclocked inputs are excluded unless set_input_delay assigns a clock", "[cdc][crossing]") {
    constexpr const char* v = "module top(input clk_a, input clk_b, input async_in, output y);\n"
                              "  reg s1;\n"
                              "  always @(posedge clk_b) s1 <= async_in;\n"
                              "  assign y = s1;\n"
                              "endmodule\n";
    auto none = analyze(v);
    CHECK(none.cdc->paths.empty());
    CHECK(none.cdc->stats.excludedNoDomainSources == 1);
    CHECK(none.countCode("CDC-NO-DOMAIN") == 1);
    const auto& skipped = none.cdc->skippedFromUnclockedSources;
    REQUIRE(skipped.size() == 1);
    CHECK(none.cdc->nodes.at(skipped.front().source).name == "top.async_in");
    CHECK(none.cdc->nodes.at(skipped.front().destination).name == "top.s1");
    CHECK(skipped.front().missingClock == MissingClock::Source);

    // clk_a clocks no register, so it must be created explicitly to be referenced.
    auto clocked = analyze(v, "create_clock -name clk_a -period 10 [get_ports clk_a]\n" + std::string(kAsync) +
                                  "set_input_delay -clock clk_a 1.0 [get_ports async_in]\n");
    const auto& p = clocked.path("top.async_in", "top.s1");
    CHECK(p.srcClockName == "clk_a");
    CHECK(clocked.cdc->skippedFromUnclockedSources.empty());

    // the same with -clock [get_clocks -of_objects [get_ports clk_a]]
    auto of = analyze(v, "create_clock -name clk_a -period 10 [get_ports clk_a]\n" + std::string(kAsync) +
                             "set_input_delay -clock [get_clocks -of_objects [get_ports clk_a]] 1.0 "
                             "[get_ports async_in]\n");
    CHECK(of.path("top.async_in", "top.s1").srcClockName == "clk_a");
    CHECK(of.countCode("CON-UNMATCHED") == 0);
    // negative: a net without a clock assigns no domain
    auto bad = analyze(v, "create_clock -name clk_a -period 10 [get_ports clk_a]\n" + std::string(kAsync) +
                              "set_input_delay -clock [get_clocks -of_objects [get_nets y]] 1.0 [get_ports async_in]\n");
    CHECK(bad.cdc->paths.empty());
    CHECK(bad.countCode("CON-UNMATCHED") == 1);
}

TEST_CASE("A reset analyzed by CDC is excluded from the skipped connection details", "[cdc][crossing]") {
    const auto result = analyze(R"(
        module top(input clk, rst, d, output reg q);
            always @(posedge clk or posedge rst)
                if (rst) q <= 0;
                else q <= d;
        endmodule
    )", "create_clock -name sys -period 10 [get_ports clk]\n"
        "set_input_delay -clock sys 0 [get_ports d]\n");
    REQUIRE(result.cdc->stats.asyncResetCrossings == 1);
    CHECK(result.cdc->skippedFromUnclockedSources.empty());
    CHECK(result.cdc->skippedToUnclockedDestinations.empty());
}

TEST_CASE("Sampling a physical input clock checks both transition edges", "[cdc][crossing][constraints]") {
    constexpr std::string_view design = R"(
        module top(input source, capture, data, output reg sampled, stored, ordinary);
            always @(negedge capture) begin
                sampled <= source;
                ordinary <= data;
            end
            always @(posedge source) stored <= source;
        endmodule
    )";
    const std::string constraints =
        "create_clock -name launch -period 10 [get_ports source]\n"
        "create_clock -name receive -period 13 [get_ports capture]\n";
    const auto result = analyze(design, constraints);
    REQUIRE(result.cdc->paths.size() == 1);
    const auto& path = result.path("top.source", "top.sampled");
    CHECK(path.srcClockName == "launch");
    CHECK(path.dstClock.edge == ir::Edge::Neg);
    CHECK(path.relation == clock::ClockRelation::Unknown);
    CHECK(std::ranges::any_of(path.notes, [](const std::string& note) {
        return note.find("'launch' rising") != std::string::npos && note.find("'launch' falling") != std::string::npos;
    }));
    REQUIRE(result.cdc->skippedFromUnclockedSources.size() == 1);
    CHECK(result.cdc->nodes[result.cdc->skippedFromUnclockedSources.front().source].name == "top.data");

    const auto inferred = analyze(design, "");
    CHECK(inferred.path("top.source", "top.sampled").srcClockName == "source");
    const auto asynchronous = constraints + "set_clock_groups -asynchronous -group launch -group receive\n";
    const auto partial = analyze(design, asynchronous +
        "set_false_path -rise_from [get_clocks launch] -to [get_clocks receive]\n");
    CHECK(partial.path("top.source", "top.sampled").timingException.empty());
    CHECK_FALSE(partial.path("top.source", "top.sampled").combinedTimingExceptionCoverage);
    const auto full = analyze(design, asynchronous +
        "set_false_path -rise_from [get_clocks launch] -to [get_clocks receive]\n"
        "set_false_path -fall_from [get_clocks launch] -to [get_clocks receive]\n");
    CHECK(full.path("top.source", "top.sampled").combinedTimingExceptionCoverage);
}

TEST_CASE("Sampling declared input clocks uses every target and preserves other vector bits", "[cdc][crossing][constraints]") {
    constexpr std::string_view design = R"(
        module top(input capture, input [2:0] io, output fabric_clock, output reg [2:0] sampled);
            assign fabric_clock = io[1] & capture;
            always @(posedge capture) sampled <= io;
        endmodule
    )";
    const auto result = analyze(design,
        "create_clock -name receive -period 13 [get_ports capture]\n"
        "create_clock -name launch -period 10 [get_ports {io[0] io[2]}]\n"
        "create_clock -name fabric -period 20 [get_ports fabric_clock]\n"
        "set_input_delay -clock receive 0 [get_ports {io[2]}]\n");
    REQUIRE(result.cdc->paths.size() == 1);
    const auto& path = result.cdc->paths.front();
    CHECK(path.srcClockName == "launch");
    CHECK(path.srcName == "top.{io[2], io[0]}");
    CHECK(path.dstBits == std::vector<std::uint32_t>{0, 2});
    REQUIRE(result.cdc->skippedFromUnclockedSources.size() == 1);
    CHECK(result.cdc->nodes[result.cdc->skippedFromUnclockedSources.front().source].name == "top.io[1]");
}

TEST_CASE("An input clock used as an asynchronous reset keeps its release check", "[cdc][crossing][reset]") {
    constexpr std::string_view design = R"(
        module top(input source, capture, output reg sampled, reset_value);
            always @(posedge capture) sampled <= source;
            always @(posedge capture or negedge source)
                if (!source) reset_value <= 0;
                else reset_value <= 1;
        endmodule
    )";
    const auto result = analyze(design,
        "create_clock -name launch -period 10 [get_ports source]\n"
        "create_clock -name receive -period 13 [get_ports capture]\n");
    CHECK(result.path("top.source", "top.sampled").relation == clock::ClockRelation::Unknown);
    const auto& reset = result.path("top.source", "top.reset_value");
    CHECK(reset.pin == Pin::AsyncReset);
    CHECK(reset.srcUnclocked);
    CHECK(reset.relation == clock::ClockRelation::Asynchronous);
    CHECK(hasHit(reset, "CDC-006"));
}

TEST_CASE("Asynchronous reset crossings become reset paths (stage 5)", "[cdc][crossing]") {
    auto r = analyze("module top(input clk_a, input clk_b, input d, output reg q);\n"
                     "  reg rst_a;\n"
                     "  always @(posedge clk_a) rst_a <= d;\n"
                     "  always @(posedge clk_b or posedge rst_a) if (rst_a) q <= 1'b0; else q <= d;\n"
                     "endmodule\n");
    REQUIRE(r.cdc->paths.size() == 1);
    const auto& p = r.path("top.rst_a", "top.q");
    CHECK(p.pin == Pin::AsyncReset);
    CHECK(r.cdc->stats.asyncResetCrossings == 1);
    CHECK(hasHit(p, "CDC-006"));
    CHECK_FALSE(hasHit(p, "CDC-001")); // reset pins are judged by CDC-006 only
}

// ---------------------------------------------------------------------------
// Synchronizers
// ---------------------------------------------------------------------------

TEST_CASE("Two-flop synchronizer is recognized and verified", "[cdc][sync]") {
    auto r = analyze(kTwoFlop);
    REQUIRE(r.cdc->paths.size() == 1);
    const auto& p = r.path("top.a", "top.s1");
    CHECK(p.syncType == SyncType::TwoFlop);
    CHECK(p.syncStages == 2);
    CHECK(p.syncStatus == SyncStatus::NecessaryConditionsVerified);
    CHECK(std::ranges::all_of(p.conditions, [](const Condition& c) { return c.satisfied; }));
    CHECK(p.syncRegisters == std::vector<std::string>{"top.s1", "top.s2"});
    CHECK(p.status == AnalysisStatus::Safe);
    CHECK(p.hits.empty());
    CHECK(r.cdc->stats.synchronizers == 1);
}

TEST_CASE("Three-flop chain inside a synchronizer module, ASYNC_REG noted", "[cdc][sync]") {
    auto r = analyze("module sync3(input clk, input d, output q);\n"
                     "  (* ASYNC_REG = \"TRUE\" *) reg [2:0] s;\n"
                     "  always @(posedge clk) s <= {s[1:0], d};\n"
                     "  assign q = s[2];\n"
                     "endmodule\n"
                     "module top(input clk_a, input clk_b, input d, output y);\n"
                     "  reg a;\n"
                     "  always @(posedge clk_a) a <= d;\n"
                     "  sync3 u (.clk(clk_b), .d(a), .q(y));\n"
                     "endmodule\n");
    // The whole vector is one register; the chain runs through its bits.
    const auto& p = r.path("top.a", "top.u.s");
    CHECK(p.syncType == SyncType::ThreeFlop);
    CHECK(p.syncRegisters == std::vector<std::string>{"top.u.s[0]", "top.u.s[1]", "top.u.s[2]"});
    CHECK(p.syncStatus == SyncStatus::NecessaryConditionsVerified);
    CHECK(std::ranges::any_of(p.notes, [](const std::string& n) { return n.find("ASYNC_REG") != std::string::npos &&
                                                                         n.find("all stages") != std::string::npos; }));
}

TEST_CASE("Chain with logic before the first stage is structure-recognized (CDC-004)", "[cdc][sync][CDC-004]") {
    auto r = analyze("module top(input clk_a, input clk_b, input d, input e, output y);\n"
                     "  reg a, c, s1, s2;\n"
                     "  always @(posedge clk_a) begin a <= d; c <= e; end\n"
                     "  always @(posedge clk_b) begin s1 <= a | c; s2 <= s1; end\n"
                     "  assign y = s2;\n"
                     "endmodule\n");
    const auto& p = r.path("top.a", "top.s1");
    CHECK(p.syncType == SyncType::TwoFlop);
    CHECK(p.syncStatus == SyncStatus::StructureRecognized);
    CHECK_FALSE(p.conditions.front().satisfied);
    CHECK(p.status == AnalysisStatus::Violation);
    REQUIRE(p.hits.size() == 1);
    CHECK(p.hits.front().ruleId == "CDC-004");
}

TEST_CASE("Multi-bit value synchronized bit by bit leaves the coherency condition unverified", "[cdc][sync]") {
    auto r = analyze("module top(input clk_a, input clk_b, input [3:0] d, output [3:0] y);\n"
                     "  reg [3:0] g, s1, s2;\n"
                     "  always @(posedge clk_a) g <= d;\n"
                     "  always @(posedge clk_b) begin s1 <= g; s2 <= s1; end\n"
                     "  assign y = s2;\n"
                     "endmodule\n");
    const auto& p = r.path("top.g", "top.s1");
    CHECK(p.width == 4);
    CHECK(p.syncType == SyncType::TwoFlop);
    CHECK(p.syncStatus == SyncStatus::ProtocolUnverified);
    REQUIRE(p.unverified.size() == 1);
    CHECK(p.unverified[0].find("Gray") != std::string::npos);
    CHECK(r.hits("CDC-003") == 0);
}

TEST_CASE("Data captured under a synchronized enable is qualified data", "[cdc][sync][CDC-003]") {
    auto r = analyze("module top(input clk_a, input clk_b, input [7:0] d, input v, output reg [7:0] q);\n"
                     "  reg [7:0] data; reg valid, v1, v2;\n"
                     "  always @(posedge clk_a) begin data <= d; valid <= v; end\n"
                     "  always @(posedge clk_b) begin v1 <= valid; v2 <= v1; if (v2) q <= data; end\n"
                     "endmodule\n");
    const auto& p = r.path("top.data", "top.q");
    CHECK(p.syncType == SyncType::QualifiedData);
    CHECK(p.syncStatus == SyncStatus::ProtocolUnverified);
    CHECK(p.syncRegisters == std::vector<std::string>{"top.v2"});
    CHECK(p.status == AnalysisStatus::Safe);
    CHECK(r.path("top.valid", "top.v1").syncType == SyncType::TwoFlop);
    CHECK(r.hits("CDC-003") == 0);
}

TEST_CASE("A data qualifier must be synchronized to a compatible capture clock", "[cdc][sync][qualifier-capture-clock]") {
    const std::string mode = GENERATE("capture", "independent", "unknown", "generated", "mixed");
    const std::string style = GENERATE("hold", "zero", "mask");
    const auto packed = GENERATE(false, true);
    const auto delayed = GENERATE(false, true);
    const auto negative = GENERATE(false, true);
    CAPTURE(mode, style, packed, delayed, negative);
    std::string rtl = "module top(input clk_a,clk_b,clk_c,sel,v,input [7:0] d,output reg [7:0] q,output reg monitor);"
                      "reg [7:0] data;reg valid,delay;";
    rtl += packed ? "reg [1:0] s;" : "reg s1,s2;";
    const auto first = packed ? "s[0]" : "s1";
    const auto last = packed ? "s[1]" : "s2";
    const auto clock = mode == "capture" ? "clk_b" : mode == "mixed" ? "sample_clock" : "clk_c";
    if (mode == "mixed")
        rtl += "wire sample_clock=sel ? clk_b : clk_c;";
    rtl += "always @(posedge clk_a)begin data<=d;valid<=v;end always @(" +
           std::string(negative ? "negedge " : "posedge ") + clock + ")begin " + first + "<=valid;" + last + "<=" + first + ";monitor<=" + last + ";end ";
    if (delayed)
        rtl += "always @(posedge clk_b)delay<=" + std::string(last) + ";";
    const auto control = delayed ? "delay" : last;
    if (style == "mask")
        rtl += "always @(posedge clk_b)q<=data & {8{" + std::string(control) + "}};";
    else
        rtl += "always @(posedge clk_b)if(" + std::string(control) + ")q<=data;" + (style == "zero" ? "else q<=0;" : "");
    rtl += "endmodule";
    std::string sdc = "create_clock -name clk_a -period 10 [get_ports clk_a]\n"
                      "create_clock -name clk_b -period 13 [get_ports clk_b]\n";
    sdc += mode == "generated" ? "create_generated_clock -name clk_c -source [get_ports clk_b] -divide_by 2 [get_ports clk_c]\n"
                               : "create_clock -name clk_c -period 17 [get_ports clk_c]\n";
    sdc += mode == "independent" || mode == "mixed"
        ? "set_clock_groups -asynchronous -group clk_a -group clk_b -group clk_c\n"
        : "set_clock_groups -asynchronous -group clk_a -group {clk_b clk_c}\n";
    auto run = analyze(rtl, sdc);
    const auto& payload = run.path("top.data", "top.q");
    const bool qualified = mode == "capture" || mode == "generated";
    CHECK((payload.syncType == SyncType::QualifiedData) == qualified);
    if (qualified) {
        CHECK(payload.syncStatus == SyncStatus::ProtocolUnverified);
        CHECK(payload.reviewStatus() == AnalysisStatus::NeedsReview);
    } else {
        CHECK(hasHit(payload, "CDC-003"));
    }
}

TEST_CASE("Qualifier through one registered level of control logic", "[cdc][sync]") {
    auto r = analyze("module top(input clk_a, input clk_b, input [7:0] d, input v, output reg [7:0] q);\n"
                     "  reg [7:0] data; reg valid, v1, v2, v3, load;\n"
                     "  always @(posedge clk_a) begin data <= d; valid <= v; end\n"
                     "  always @(posedge clk_b) begin\n"
                     "    v1 <= valid; v2 <= v1; v3 <= v2;\n"
                     "    load <= v2 & ~v3;           // edge detect, registered\n"
                     "    q <= load ? data : q;\n"
                     "  end\n"
                     "endmodule\n");
    CHECK(r.path("top.data", "top.q").syncType == SyncType::QualifiedData);
}

TEST_CASE("Retimed qualifiers cover lowered synchronous clear data without bypassing controls", "[cdc][sync][retimed-qualifier]") {
    const auto depth = GENERATE(1, 2, 3);
    const auto bound = GENERATE(0, 1, 2);
    const std::string kind = GENERATE("plain", "clear", "preset", "async-clear", "async-preset", "inverted", "bypass", "foreign", "opposite");
    CAPTURE(depth, bound, kind);
    std::string rtl = "module top(input clk_a,clk_b,rst,bypass,input [7:0] d,input v,"
                      "output reg [7:0] q,output reg monitor);reg [7:0] data;reg valid,v1,v2;";
    for (int n = 0; n < depth; ++n)
        rtl += "reg delay" + std::to_string(n) + ";";
    rtl += "always @(posedge clk_a)begin data<=d;valid<=v;end "
           "always @(posedge clk_b)begin v1<=valid;v2<=v1;monitor<=v2;end ";
    for (int n = 0; n < depth; ++n) {
        const auto prior = n == 0 ? std::string("v2") : "delay" + std::to_string(n - 1);
        const auto clock = kind == "foreign" ? "posedge clk_a" : kind == "opposite" ? "negedge clk_b" : "posedge clk_b";
        const bool async = n == 0 && (kind == "async-clear" || kind == "async-preset");
        rtl += "always @(" + std::string(clock) + (async ? " or posedge rst" : "") + ") ";
        if (n == 0 && (kind == "clear" || kind == "preset" || async))
            rtl += "if(rst) delay0<=1'b" + std::string(kind == "clear" || kind == "async-clear" ? "0" : "1") + ";else ";
        rtl += "delay" + std::to_string(n) + "<=" + (kind == "inverted" && n == 0 ? "~" : "") + prior + (kind == "bypass" && n == 0 ? "|bypass" : "") + ";";
    }
    rtl += "always @(posedge clk_b)if(" + std::string(kind == "inverted" ? "!" : "") + "delay" + std::to_string(depth - 1) + ")q<=data;else q<=0;endmodule";
    CdcOptions options;
    options.maxQualifierDepth = static_cast<std::uint32_t>(bound);
    auto run = analyze(rtl, kAsync, options);
    const auto& payload = run.path("top.data", "top.q");
    const bool qualified = depth <= bound && (kind == "plain" || kind == "clear" || kind == "async-clear" || kind == "inverted");
    CHECK((payload.syncType == SyncType::QualifiedData) == qualified);
    if (qualified) {
        CHECK(payload.syncStatus == SyncStatus::ProtocolUnverified);
        CHECK(payload.reviewStatus() == AnalysisStatus::NeedsReview);
        CHECK_FALSE(payload.unverified.empty());
        CHECK_FALSE(hasHit(payload, "CDC-003"));
    }
}

TEST_CASE("Retimed common reset cannot replace a data qualifier", "[cdc][sync][retimed-qualifier]") {
    const auto resetDepth = GENERATE(0, 1, 3);
    const std::string style = GENERATE("clear", "mask", "select");
    const auto asyncSourceReset = GENERATE(false, true);
    const auto foreignResetState = GENERATE(false, true);
    CAPTURE(resetDepth, style, asyncSourceReset, foreignResetState);
    std::string rtl = "module top(input clk_a,clk_b,clk_c,rst,valid_in,input [7:0] d,local_data,"
                      "output reg [7:0] q,output reg monitor);"
                      "reg [7:0] data;reg flag,valid,v1,v2,b1,b2,bdelay;";
    for (int n = 0; n < resetDepth; ++n)
        rtl += "reg reset" + std::to_string(n) + ";";
    rtl += "always @(posedge clk_a)begin flag<=rst;valid<=valid_in;end ";
    if (resetDepth > 0) {
        rtl += "always @(posedge " + std::string(foreignResetState ? "clk_c" : "clk_a") + ")begin ";
        for (int n = 0; n < resetDepth; ++n)
            rtl += "reset" + std::to_string(n) + "<=" + (n == 0 ? std::string("flag") : "reset" + std::to_string(n-1)) + ";";
        rtl += "end ";
    }
    const auto sourceReset = resetDepth == 0 ? std::string("flag") : "reset" + std::to_string(resetDepth-1);
    rtl += "always @(posedge clk_a" + (asyncSourceReset ? " or posedge " + sourceReset : "") + ") "
           "if(" + sourceReset + ")data<=0;else data<=d; "
           "always @(posedge clk_b)begin b1<=flag;b2<=b1;bdelay<=b2;monitor<=b2;v1<=valid;v2<=v1;end ";
    if (style == "mask")
        rtl += "always @(posedge clk_b)q<=data & {8{~bdelay}};";
    else
        rtl += "always @(posedge clk_b)if(bdelay)q<=0;else q<=" +
               std::string(style == "select" ? "v2 ? data : local_data" : "data") + ";";
    rtl += "endmodule";
    auto run = analyze(rtl);
    const auto& payload = run.path("top.data", "top.q");
    if (style == "select") {
        CHECK(payload.syncType == SyncType::QualifiedData);
        CHECK(payload.syncRegisters == std::vector<std::string>{"top.v2"});
        CHECK(payload.reviewStatus() == AnalysisStatus::NeedsReview);
    } else {
        CHECK(payload.syncType != SyncType::QualifiedData);
        CHECK(hasHit(payload, "CDC-003"));
    }
}

TEST_CASE("Source data decoded under a synchronized qualifier", "[cdc][sync]") {
    // microwatt DMI: the address from the JTAG domain is decoded in the system
    // domain only while the synchronized request is high
    auto r = analyze("module top(input clk_a, input clk_b, input [3:0] a, input v, input [7:0] x,\n"
                     "           output reg [7:0] q, output reg req, output reg q2, output reg q3);\n"
                     "  reg [3:0] addr; reg valid, v1, v2;\n"
                     "  always @(posedge clk_a) begin addr <= a; valid <= v; end\n"
                     "  always @(posedge clk_b) begin\n"
                     "    v1 <= valid; v2 <= v1;\n"
                     "    if (v2 && addr == 4'd3) q <= x;        // enable from the source, qualified\n"
                     "    req <= (addr == 4'd5) ? v2 : 1'b0;     // the source selects the qualifier\n"
                     "    q2 <= (addr == 4'd6) ? x[0] : 1'b0;    // no qualifier\n"
                     "    q3 <= addr[0] ^ v2;                    // source as data next to the qualifier\n"
                     "  end\n"
                     "endmodule\n");
    const auto& e = r.path("top.addr", "top.q");
    CHECK(e.pin == Pin::Enable);
    CHECK(e.syncType == SyncType::QualifiedData);
    CHECK(e.syncRegisters == std::vector<std::string>{"top.v2"});
    CHECK(r.path("top.addr", "top.req").syncType == SyncType::QualifiedData);
    CHECK(r.path("top.addr", "top.q2").syncStatus == SyncStatus::NotSynchronized);
    CHECK(r.path("top.addr", "top.q3").syncStatus == SyncStatus::NotSynchronized);
}

TEST_CASE("Decoded source data under a qualifier is no flop chain behind logic", "[cdc][sync][CDC-004]") {
    // microwatt DMI write flag: we <= (op == WR) when the synchronized request
    // is high, then registered again; without the qualifier it stays CDC-004
    auto r = analyze("module top(input clk_a, input clk_b, input [1:0] o, input v, output reg w2, output reg u2,\n"
                     "           output reg x1, output reg x2, output reg x3, output reg x4, input le);\n"
                     "  reg [1:0] op; reg valid, v1, v2, w1, u1;\n"
                     "  always @(posedge clk_a) begin op <= o; valid <= v; end\n"
                     "  always @(posedge clk_b) begin\n"
                     "    v1 <= valid; v2 <= v1;\n"
                     "    w1 <= v2 ? (op == 2'd2) : 1'b0; w2 <= w1;\n"
                     "    u1 <= (op == 2'd1); u2 <= u1;\n"
                     "    x1 <= v2 & op[0];                // AND with the qualifier\n"
                     "    x2 <= v2 | op[0];                // OR does not block the source\n"
                     "    x3 <= op[1] & (le & v2);         // AND tree\n"
                     "    x4 <= op[1] & ~v2;               // inverted qualifier\n"
                     "  end\n"
                     "endmodule\n");
    CHECK(r.path("top.op", "top.w1").syncType == SyncType::QualifiedData);
    CHECK(r.path("top.op", "top.x1").syncType == SyncType::QualifiedData);
    CHECK(r.path("top.op", "top.x2").syncStatus != SyncStatus::ProtocolUnverified);
    CHECK(r.path("top.op", "top.x3").syncType == SyncType::QualifiedData);
    CHECK(r.path("top.op", "top.x4").syncType == SyncType::QualifiedData);
    const auto& u = r.path("top.op", "top.u1");
    CHECK(u.syncType == SyncType::TwoFlop);
    CHECK(r.hits("CDC-004") == 1);
}

// ---------------------------------------------------------------------------
// Rules: positive and negative examples
// ---------------------------------------------------------------------------

TEST_CASE("CDC-001 positive: single bit through logic", "[CDC-001]") {
    auto r = analyze("module top(input clk_a, input clk_b, input d, input e, output reg q);\n"
                     "  reg a;\n"
                     "  always @(posedge clk_a) a <= d;\n"
                     "  always @(posedge clk_b) q <= a & e;\n"
                     "endmodule\n");
    const auto& p = r.path("top.a", "top.q");
    CHECK(p.syncType == SyncType::None);
    REQUIRE(hasHit(p, "CDC-001"));
    CHECK(p.hits.front().severity == Severity::Error);
    CHECK(p.status == AnalysisStatus::Violation);
    CHECK(p.cls == CrossingClass::SingleBitData);
}

TEST_CASE("CDC-001 positive: crossing into a clock enable", "[CDC-001]") {
    auto r = analyze("module top(input clk_a, input clk_b, input d, output reg [3:0] cnt);\n"
                     "  reg go;\n"
                     "  always @(posedge clk_a) go <= d;\n"
                     "  always @(posedge clk_b) if (go) cnt <= cnt + 4'd1;\n"
                     "endmodule\n");
    const auto& p = r.path("top.go", "top.cnt");
    CHECK(p.pin == Pin::Enable);
    CHECK(hasHit(p, "CDC-001"));
    CHECK(p.cls == CrossingClass::SingleBitControl);
}

TEST_CASE("CDC-001 negative: synchronized or related clocks", "[CDC-001]") {
    CHECK(analyze(kTwoFlop).hits("CDC-001") == 0);
    auto sync = analyze("module top(input clk_a, input clk_b, input d, input e, output reg q);\n"
                        "  reg a;\n"
                        "  always @(posedge clk_a) a <= d;\n"
                        "  always @(posedge clk_b) q <= a & e;\n"
                        "endmodule\n",
                        "create_clock -name A -period 10 [get_ports clk_a]\n"
                        "create_generated_clock -name B -source [get_ports clk_a] -divide_by 2 [get_ports clk_b]\n");
    CHECK(sync.cdc->paths.empty());
}

TEST_CASE("CDC-002 positive: single flop used directly", "[CDC-002]") {
    auto r = analyze("module top(input clk_a, input clk_b, input d, input e, output reg y);\n"
                     "  reg a, s1;\n"
                     "  always @(posedge clk_a) a <= d;\n"
                     "  always @(posedge clk_b) begin s1 <= a; y <= s1 ^ e; end\n"
                     "endmodule\n");
    const auto& p = r.path("top.a", "top.s1");
    CHECK(p.syncType == SyncType::SingleFlop);
    REQUIRE(hasHit(p, "CDC-002"));
    CHECK_FALSE(hasHit(p, "CDC-001"));
    CHECK(p.hits.front().severity == Severity::Warning);
}

TEST_CASE("CDC-002 positive: first synchronizer stage tapped", "[CDC-002]") {
    auto r = analyze("module top(input clk_a, input clk_b, input d, input e, output y, output reg z);\n"
                     "  reg a, s1, s2;\n"
                     "  always @(posedge clk_a) a <= d;\n"
                     "  always @(posedge clk_b) begin s1 <= a; s2 <= s1; z <= s1 & e; end\n"
                     "  assign y = s2;\n"
                     "endmodule\n");
    const auto& p = r.path("top.a", "top.s1");
    CHECK(p.syncType == SyncType::TwoFlop);
    CHECK(p.syncStatus == SyncStatus::StructureRecognized);
    CHECK(hasHit(p, "CDC-002"));
}

TEST_CASE("CDC-002 checks output logic on the crossing bit of a synchronizer", "[CDC-002]") {
    const std::string rtl = R"(module top(input clk_a, clk_b, d, output wire q, tap);
        reg tx;
        reg [1:0] meta, last_stage;
        always @(posedge clk_a) tx <= d;
        always @(posedge clk_b) begin
            meta <= {1'b0, tx};
            last_stage <= meta;
        end
        assign q = last_stage[0];
        assign tap = !meta[TAP_BIT];
    endmodule)";
    auto design = [&](char bit) {
        auto source = rtl;
        source.replace(source.find("TAP_BIT"), std::string_view("TAP_BIT").size(), 1, bit);
        return analyze(source);
    };
    auto early = design('0');
    const auto& p = early.path("top.tx", "top.meta");
    CHECK(p.syncStatus == SyncStatus::StructureRecognized);
    CHECK(hasHit(p, "CDC-002"));
    CHECK(std::ranges::any_of(p.notes, [](const auto& note) {
        return note.find("top.tap") != std::string::npos;
    }));

    auto otherBit = design('1');
    const auto& safe = otherBit.path("top.tx", "top.meta");
    CHECK(safe.syncStatus == SyncStatus::NecessaryConditionsVerified);
    CHECK_FALSE(hasHit(safe, "CDC-002"));
}

TEST_CASE("CDC-002 uses actual bits for a non-contiguous output dependency", "[CDC-002]") {
    const std::string rtl = R"(module top(input clk_a, clk_b, d, enable, output wire stable, tap);
        reg tx, side_a, side_b;
        reg [2:0] meta, settled;
        always @(posedge clk_a) tx <= d;
        always @(posedge clk_b) begin
            side_a <= d;
            side_b <= enable;
            meta <= {side_b, tx, side_a};
            settled <= meta;
        end
        assign stable = settled[1];
        assign tap = meta[0] ^ meta[TAP_BIT];
    endmodule)";
    auto design = [&](char bit) {
        auto source = rtl;
        source.replace(source.find("TAP_BIT"), std::string_view("TAP_BIT").size(), 1, bit);
        return analyze(source);
    };
    const auto throughLogic = design('1');
    CHECK(hasHit(throughLogic.path("top.tx", "top.meta"), "CDC-002"));
    const auto skipsCrossing = design('2');
    const auto& safe = skipsCrossing.path("top.tx", "top.meta");
    CHECK(safe.syncStatus == SyncStatus::NecessaryConditionsVerified);
    CHECK_FALSE(hasHit(safe, "CDC-002"));
}

TEST_CASE("CDC-002 negative and minSyncStages option", "[CDC-002]") {
    CHECK(analyze(kTwoFlop).hits("CDC-002") == 0);
    CdcOptions three;
    three.minSyncStages = 3;
    // With a minimum of three stages, a clean two-flop chain is reported.
    auto r = analyze(kTwoFlop, kAsync, three);
    CHECK(r.hits("CDC-002") == 1);
    CdcOptions one;
    one.minSyncStages = 1;
    auto single = analyze("module top(input clk_a, input clk_b, input d, output reg y);\n"
                          "  reg a, s1;\n"
                          "  always @(posedge clk_a) a <= d;\n"
                          "  always @(posedge clk_b) begin s1 <= a; y <= s1; end\n"
                          "endmodule\n",
                          kAsync, one);
    // s1 -> y is a two-flop chain; nothing to report either way.
    CHECK(single.hits("CDC-002") == 0);
}

TEST_CASE("CDC-003 positive: bus captured directly", "[CDC-003]") {
    auto r = analyze("module top(input clk_a, input clk_b, input [7:0] d, output reg [7:0] r2);\n"
                     "  reg [7:0] bus, q;\n"
                     "  always @(posedge clk_a) bus <= d;\n"
                     "  always @(posedge clk_b) begin q <= bus; r2 <= q; end\n"
                     "endmodule\n");
    // Each bit has a two-flop chain with only r2 exposed. CDC-008 checks
    // the data coherence of the independently synchronized bits.
    const auto& p = r.path("top.bus", "top.q");
    CHECK(p.width == 8);
    CHECK(p.syncStatus == SyncStatus::ProtocolUnverified);

    auto direct = analyze("module top(input clk_a, input clk_b, input [7:0] d, input [7:0] e, output reg [7:0] q);\n"
                          "  reg [7:0] bus;\n"
                          "  always @(posedge clk_a) bus <= d;\n"
                          "  always @(posedge clk_b) q <= bus + e;\n"
                          "endmodule\n");
    const auto& pd = direct.path("top.bus", "top.q");
    REQUIRE(hasHit(pd, "CDC-003"));
    CHECK(pd.cls == CrossingClass::MultiBitData);
    CHECK(pd.hits.front().severity == Severity::Error);
}

TEST_CASE("CDC-003 positive: memory read in another domain", "[CDC-003]") {
    auto r = analyze("module top(input clk_a, input clk_b, input [1:0] wa, input [1:0] ra, input [7:0] wd,\n"
                     "           output reg [7:0] rd);\n"
                     "  reg [7:0] mem [0:3];\n"
                     "  always @(posedge clk_a) mem[wa] <= wd;\n"
                     "  always @(posedge clk_b) rd <= mem[ra];\n"
                     "endmodule\n");
    const auto& p = r.path("top.mem", "top.rd");
    CHECK(hasHit(p, "CDC-003"));
    CHECK(p.width == 8); // one element per read, not the whole array
}

TEST_CASE("A reset synchronizer is not a data qualifier", "[CDC-003][sync]") {
    auto r = analyze("module top(input clk_a, input clk_b, input rst_a, input [7:0] d, output reg [7:0] q);\n"
                     "  reg [7:0] data; reg r1, r2, r3;\n"
                     "  always @(posedge clk_a) data <= d;\n"
                     "  always @(posedge clk_a or posedge rst_a) if (rst_a) r1 <= 1'b1; else r1 <= 1'b0;\n"
                     "  always @(posedge clk_b) begin r2 <= r1; r3 <= r2; end\n"
                     "  always @(posedge clk_b) if (r3) q <= 8'd0; else q <= data;\n"
                     "endmodule\n");
    CHECK(r.path("top.r1", "top.r2").syncType == SyncType::TwoFlop);
    const auto& p = r.path("top.data", "top.q");
    CHECK(p.syncType != SyncType::QualifiedData);
    CHECK(hasHit(p, "CDC-003"));
}

TEST_CASE("CDC-003 negative: qualified data", "[CDC-003]") {
    auto r = analyze("module top(input clk_a, input clk_b, input [7:0] d, input v, output reg [7:0] q);\n"
                     "  reg [7:0] data; reg valid, v1, v2;\n"
                     "  always @(posedge clk_a) begin data <= d; valid <= v; end\n"
                     "  always @(posedge clk_b) begin v1 <= valid; v2 <= v1; if (v2) q <= data; end\n"
                     "endmodule\n");
    CHECK(r.hits("CDC-003") == 0);
}

TEST_CASE("CDC-010 positive: unconstrained clocks; other hits need review", "[CDC-010]") {
    auto r = analyze("module top(input clk_a, input clk_b, input d, input e, output reg q);\n"
                     "  reg a;\n"
                     "  always @(posedge clk_a) a <= d;\n"
                     "  always @(posedge clk_b) q <= a & e;\n"
                     "endmodule\n",
                     "");
    const auto& p = r.path("top.a", "top.q");
    CHECK(p.relation == clock::ClockRelation::Unknown);
    REQUIRE(hasHit(p, "CDC-010"));
    REQUIRE(hasHit(p, "CDC-001"));
    for (const auto& h : p.hits)
        CHECK(h.status == AnalysisStatus::NeedsReview);
    CHECK(p.status == AnalysisStatus::NeedsReview);
}

TEST_CASE("CDC-010 negative: constrained, assume_async, assume_sync", "[CDC-010]") {
    CHECK(analyze(kTwoFlop).hits("CDC-010") == 0);

    CdcOptions async;
    async.unknownRelation = UnknownRelationPolicy::AssumeAsync;
    auto a = analyze("module top(input clk_a, input clk_b, input d, input e, output reg q);\n"
                     "  reg x;\n"
                     "  always @(posedge clk_a) x <= d;\n"
                     "  always @(posedge clk_b) q <= x & e;\n"
                     "endmodule\n",
                     "", async);
    CHECK(a.hits("CDC-010") == 0);
    CHECK(a.path("top.x", "top.q").status == AnalysisStatus::Violation);

    CdcOptions sync;
    sync.unknownRelation = UnknownRelationPolicy::AssumeSync;
    CHECK(analyze(kTwoFlop, "", sync).cdc->paths.empty());
}

// ---------------------------------------------------------------------------
// Examples (designs with known, hand-placed crossings)
// ---------------------------------------------------------------------------


TEST_CASE("Smoke example: valid synchronized, data qualified, status bit by bit", "[cdc][example]") {
    const auto dir = test::examplesDir() / "smoke";
    auto r = analyzeExample("smoke", {"rtl/sync_2ff.v", "rtl/tx_domain.v", "rtl/rx_domain.v", "rtl/top.v"}, "top",
                            "constraints/clocks.sdc", {dir / "rtl" / "include"});
    CHECK(r.cdc->paths.size() == 7);
    CHECK(r.path("top.u_tx.valid", "top.u_rx.u_valid_sync.meta").syncType == SyncType::TwoFlop);
    CHECK(r.path("top.u_tx.data", "top.u_rx.data_out").syncType == SyncType::QualifiedData);
    for (int i = 0; i < 4; ++i) {
        const auto& p = r.path("top.u_tx.status", "top.u_rx.g_status[" + std::to_string(i) + "].u_sync.meta");
        CHECK(p.syncType == SyncType::TwoFlop);
        CHECK(p.splitWith.size() == 3);
        // status[3:0] is split over four synchronizers (CDC-008); the bits only
        // leave the design through a port, so they are not read together inside it.
        CHECK(hasHit(p, "CDC-008"));
        CHECK(p.status == AnalysisStatus::NeedsReview);
    }
    // rst_b_n is an input without clock domain resetting 11 clk_b registers.
    const auto& rst = r.path("top.rst_b_n", "top.u_rx.data_out");
    CHECK(rst.pin == Pin::AsyncReset);
    CHECK(rst.groupSize == 11);
    CHECK(rst.srcUnclocked);
    CHECK(hasHit(rst, "CDC-006"));
    CHECK(rst.status == AnalysisStatus::PotentialRisk);
    CHECK(r.hits("CDC-001") + r.hits("CDC-002") + r.hits("CDC-003") + r.hits("CDC-010") == 0);
}

TEST_CASE("Async FIFO example: Gray pointers recognized and verified", "[cdc][example][gray]") {
    auto r = analyzeExample("async_fifo",
                            {"rtl/fifomem.v", "rtl/sync_r2w.v", "rtl/sync_w2r.v", "rtl/rptr_empty.v", "rtl/wptr_full.v",
                             "rtl/afifo.v"},
                            "afifo", "constraints/afifo.xdc");
    REQUIRE(r.cdc->paths.size() == 4); // two Gray pointers, two external resets
    for (const auto& [src, dst] : {std::pair{"afifo.u_wptr_full.wptr", "afifo.u_sync_w2r.rq1_wptr"},
                                   std::pair{"afifo.u_rptr_empty.rptr", "afifo.u_sync_r2w.wq1_rptr"}}) {
        const auto& p = r.path(src, dst);
        CHECK(p.width == 5);
        CHECK(p.syncType == SyncType::Gray);
        CHECK(p.syncStages == 2);
        // bin + (inc & ~full): the increment is proven to be at most one.
        CHECK(p.syncStatus == SyncStatus::NecessaryConditionsVerified);
        CHECK(p.unverified.empty());
        CHECK(p.hits.empty());
    }
    CHECK(r.hits("CDC-006") == 2); // wrst_n / rrst_n: inputs without clock domain
    CHECK(r.hits("CDC-008") == 0);
}

TEST_CASE("cdc_rules example: every hand-placed crossing is classified", "[cdc][example]") {
    auto r = analyzeExample("cdc_rules", {"rtl/cdc_rules.v"}, "cdc_rules", "constraints/cdc_rules.sdc");
    // See examples/cdc_rules/README.md for the intended result of each case.
    CHECK(hasHit(r.path("cdc_rules.a_flag", "cdc_rules.b_flag_and"), "CDC-001"));
    CHECK(hasHit(r.path("cdc_rules.a_go", "cdc_rules.b_cnt"), "CDC-001"));
    CHECK(hasHit(r.path("cdc_rules.a_lvl", "cdc_rules.b_lvl_s1"), "CDC-002"));
    CHECK(hasHit(r.path("cdc_rules.a_tap", "cdc_rules.b_tap_s1"), "CDC-002"));
    CHECK(hasHit(r.path("cdc_rules.a_bus", "cdc_rules.b_bus_sum"), "CDC-003"));
    CHECK(r.path("cdc_rules.a_req", "cdc_rules.u_req_sync.meta").syncType == SyncType::TwoFlop);
    CHECK(r.path("cdc_rules.a_x", "cdc_rules.b_x_s1").syncType == SyncType::ThreeFlop);
    CHECK(r.path("cdc_rules.a_data", "cdc_rules.b_data").syncType == SyncType::QualifiedData);
    CHECK(r.path("cdc_rules.a_p", "cdc_rules.b_or_s1").syncStatus == SyncStatus::StructureRecognized);
    CHECK(hasHit(r.path("cdc_rules.a_p", "cdc_rules.b_or_s1"), "CDC-004"));
    CHECK(hasHit(r.path("cdc_rules.a_q", "cdc_rules.b_or_s1"), "CDC-004"));
    const auto& u = r.path("cdc_rules.a_tog", "cdc_rules.c_s1");
    CHECK(hasHit(u, "CDC-010"));
    CHECK(u.syncType == SyncType::Toggle);
    CHECK(r.path("cdc_rules.a_valid", "cdc_rules.u_valid_sync.meta").syncType == SyncType::Toggle);
    // dout XORs b_data (captured under the synchronized a_valid) into every
    // bit, together with five other synchronizer outputs (README, case 11).
    for (const auto& [src, dst] :
         {std::pair{"cdc_rules.a_tap", "cdc_rules.b_tap_s1"}, std::pair{"cdc_rules.a_x", "cdc_rules.b_x_s1"},
          std::pair{"cdc_rules.a_p", "cdc_rules.b_or_s1"}, std::pair{"cdc_rules.a_q", "cdc_rules.b_or_s1"},
          std::pair{"cdc_rules.a_req", "cdc_rules.u_req_sync.meta"}})
        CHECK(hasHit(r.path(src, dst), "CDC-005"));
    const auto& valid = r.path("cdc_rules.a_valid", "cdc_rules.u_valid_sync.meta");
    REQUIRE(valid.reconvergences.size() == 1);
    CHECK(valid.reconvergences[0].at == "cdc_rules.dout");
    CHECK(valid.reconvergences[0].paths.size() == 5);
    CHECK(r.hits("CDC-001") == 2);
    CHECK(r.hits("CDC-002") == 2);
    CHECK(r.hits("CDC-003") == 1);
    CHECK(r.hits("CDC-004") == 2);
    CHECK(r.hits("CDC-005") == 6);
    CHECK(r.hits("CDC-010") == 1);
}

TEST_CASE("Register-level datapath-only max delays and false paths constrain single crossings", "[cdc][constraints]") {
    constexpr const char* v = "module top(input clk_a, input clk_b, input d, input e, output reg q1, output reg q2);\n"
                              "  reg a, b, s1, s2, t1, t2;\n"
                              "  always @(posedge clk_a) begin a <= d; b <= e; end\n"
                              "  always @(posedge clk_b) begin s1 <= a; s2 <= s1; q1 <= s2; t1 <= b; t2 <= t1; q2 <= t2; end\n"
                              "endmodule\n";
    const std::string clocks = "create_clock -name clk_a -period 10 [get_ports clk_a]\n"
                               "create_clock -name clk_b -period 7 [get_ports clk_b]\n";
    auto r = analyze(v, clocks + "set_max_delay -datapath_only -from [get_cells a_reg] -to [get_cells s1_reg] 10.0\n");
    const auto& p = r.path("top.a", "top.s1");
    CHECK(p.relation == clock::ClockRelation::Asynchronous);
    CHECK(std::ranges::any_of(p.notes, [](const std::string& n) { return n.find("set_max_delay -datapath_only") != std::string::npos; }));
    CHECK(p.status == AnalysisStatus::Safe);
    CHECK(r.path("top.b", "top.t1").relation == clock::ClockRelation::Unknown); // not covered
    CHECK(r.countCode("CON-UNSUPPORTED-COMMAND") == 0);

    auto fp = analyze(v, clocks + "set_false_path -from [get_cells {a_reg b_reg}] -to [get_cells -hier *1_reg]\n");
    CHECK(fp.path("top.a", "top.s1").relation == clock::ClockRelation::Asynchronous);
    CHECK(fp.path("top.b", "top.t1").relation == clock::ClockRelation::Asynchronous);
    // negative: a max delay that is not datapath-only constrains nothing for CDC
    auto plain = analyze(v, clocks + "set_max_delay -from [get_cells a_reg] -to [get_cells s1_reg] 10.0\n");
    CHECK(plain.path("top.a", "top.s1").relation == clock::ClockRelation::Unknown);
    // negative: pin queries with filters and -of_objects are not evaluated
    // (no warning, no exception)
    auto filt = analyze(v, clocks + "set_max_delay 2 -quiet -from [get_pins -filter {REF_PIN_NAME == C} -of_objects "
                                    "[get_cells -hier -filter {ars_ff1 == TRUE}]] -to [get_cells s1_reg]\n");
    CHECK(filt.path("top.a", "top.s1").relation == clock::ClockRelation::Unknown);
    CHECK(filt.countCode("CON-UNSUPPORTED-OPTION") == 0);
    CHECK(filt.countCode("CON-UNMATCHED") == 0);
    // A cell filter on an unavailable property leaves the exception unresolved.
    auto unk = analyze(v, clocks + "set_false_path -from [get_cells -hier -filter {X == 1}] -to [get_cells s1_reg]\n");
    CHECK(unk.path("top.a", "top.s1").relation == clock::ClockRelation::Unknown);
    CHECK(unk.countCode("CON-UNSUPPORTED-OPTION") == 1);
    CHECK(unk.countCode("CON-TCL-DEFERRED-OPERAND") == 1);
    // negative: an exception whose -to matches nothing warns
    auto none = analyze(v, clocks + "set_false_path -from [get_cells a_reg] -to [get_cells nothing_reg]\n");
    CHECK(none.countCode("CON-UNMATCHED") >= 1);
    CHECK(none.path("top.a", "top.s1").relation == clock::ClockRelation::Unknown);
}

TEST_CASE("Clock false paths require both timing checks on the same directed edge pair", "[cdc][constraints]") {
    constexpr const char* design = R"(
        module top(input clk, d, output clk_fwd, output reg qn, qp, fn, reverse_path);
            reg src_pos, src_neg;
            assign clk_fwd = ~clk;
            wire inverse = ~clk_fwd;
            always @(posedge clk) begin
                src_pos <= d;
                reverse_path <= qn;
            end
            always @(negedge clk) src_neg <= d;
            always @(posedge inverse) begin
                qn <= src_pos;
                fn <= src_neg;
            end
            always @(posedge clk_fwd) qp <= src_pos;
        endmodule
    )";
    const std::string clocks = R"(
        create_clock -name A -period 10 [get_ports clk]
        create_generated_clock -name B -source [get_ports clk] -divide_by 1 -invert [get_ports clk_fwd]
        set_input_delay -clock A 0 [get_ports d]
    )";
    const std::string setup = "set_false_path -rise_from [get_clocks A] -fall_to [get_clocks B] -setup\n";
    const auto partial = analyze(design, clocks + setup);
    CHECK(partial.cdc->paths.empty());
    const auto disjoint = analyze(design, clocks + setup +
        "set_false_path -rise_from [get_clocks A] -rise_to [get_clocks B] -hold\n");
    CHECK(disjoint.cdc->paths.empty());
    const auto complete = analyze(design, clocks + setup +
        "set_false_path -rise_from [get_clocks A] -fall_to [get_clocks B] -hold\n");
    REQUIRE(complete.cdc->paths.size() == 1);
    const auto& path = complete.path("top.src_pos", "top.qn");
    CHECK(path.relation == clock::ClockRelation::Asynchronous);
    CHECK(path.srcClock.edge == ir::Edge::Pos);
    CHECK(path.dstClock.edge == ir::Edge::Neg);
    CHECK(path.timingException.find("-setup") != std::string::npos);
    CHECK(path.timingException.find("-hold") != std::string::npos);
    CHECK(complete.countCode("CON-UNMATCHED") == 0);
}

TEST_CASE("A clock-edge exception must cover every crossing edge to attach a waiver selector", "[cdc][constraints]") {
    constexpr const char* design = R"(
        module top(input clk_a, clk_b, d, output reg q);
            always @(posedge clk_b) q <= d;
        endmodule
    )";
    const std::string clocks = R"(
        create_clock -name A -period 10 [get_ports clk_a]
        create_clock -name B -period 13 [get_ports clk_b]
        set_clock_groups -asynchronous -group A -group B
        set_input_delay -clock A 0 [get_ports d]
    )";
    const std::string exception = "set_false_path -rise_from [get_clocks A] -to [get_clocks B]\n";
    const auto oneEdge = analyze(design, clocks + exception);
    CHECK_FALSE(oneEdge.path("top.d", "top.q").timingException.empty());
    const auto bothEdges = analyze(design, clocks +
        "set_input_delay -clock A -clock_fall -add_delay 0 [get_ports d]\n" + exception);
    REQUIRE(bothEdges.cdc->paths.size() == 1);
    CHECK(bothEdges.path("top.d", "top.q").timingException.empty());
}

TEST_CASE("Clock false paths use the selected output delay edge", "[cdc][outputs][sdc]") {
    constexpr const char* design = R"(
        module top(input clk, d, output clk_fwd, output reg q);
            assign clk_fwd = ~clk;
            always @(posedge clk) q <= d;
        endmodule
    )";
    const std::string clocks =
        "create_clock -name A -period 10 [get_ports clk]\n"
        "create_generated_clock -name B -source [get_ports clk] -divide_by 1 -invert [get_ports clk_fwd]\n"
        "set_input_delay -clock A 0 [get_ports d]\n"
        "set_output_delay -clock B -clock_fall -min 0 [get_ports q]\n"
        "set_output_delay -clock B -add_delay -max 0 [get_ports q]\n";
    CHECK(analyze(design, clocks).cdc->outputs.empty());
    const auto untimed = analyze(design, clocks +
        "set_false_path -rise_from [get_clocks A] -fall_to [get_clocks B]\n");
    REQUIRE(untimed.cdc->outputs.size() == 1);
    const auto& output = untimed.cdc->outputs.front();
    CHECK(output.outClock == "B");
    CHECK(output.srcClock == "A");
    CHECK(output.relation == clock::ClockRelation::Asynchronous);
    CHECK(output.loc.line == 4);
    CHECK(output.ports == std::vector<std::string>{"top.q"});
}

TEST_CASE("Vendor Tcl constraint scripts: foreach over instances by REF_NAME, regexp, per-instance max delays", "[cdc][constraints]") {
    // the style of alexforencich's sync_reset.tcl / axis_async_fifo.tcl
    constexpr const char* v = "module sync2(input clk, input d, output q);\n"
                              "  reg s1, s2;\n"
                              "  always @(posedge clk) begin s1 <= d; s2 <= s1; end\n"
                              "  assign q = s2;\n"
                              "endmodule\n"
                              "module top(input clk_a, input clk_b, input d, input e, output q0, output q1);\n"
                              "  reg a, b;\n"
                              "  always @(posedge clk_a) begin a <= d; b <= e; end\n"
                              "  sync2 u_s0 (.clk(clk_b), .d(a), .q(q0));\n"
                              "  sync2 u_s1 (.clk(clk_b), .d(b), .q(q1));\n"
                              "endmodule\n";
    const std::string clocks = "create_clock -name clk_a -period 10 [get_ports clk_a]\n"
                               "create_clock -name clk_b -period 7 [get_ports clk_b]\n";
    const std::string script =
        "foreach inst [get_cells -hier -filter {(ORIG_REF_NAME == %M || REF_NAME == %M)}] {\n"
        "    puts \"Inserting timing constraints for sync2 instance $inst\"\n"
        "    set read_clk [get_clocks -of_objects [get_cells \"$inst/s1_reg $inst/s2_reg\"]]\n"
        "    set read_clk_period [if {[llength $read_clk]} {get_property -min PERIOD $read_clk} {expr 1.0}]\n"
        "    set sync_ffs [get_cells -quiet -hier -regexp {.*/s[12]_reg} -filter \"PARENT == $inst\"]\n"
        "    if {[llength $sync_ffs]} {\n"
        "        set_property ASYNC_REG TRUE $sync_ffs\n"
        "        set_max_delay -from [get_cells -hier -regexp {[ab]_reg}] -to [get_cells \"$inst/s1_reg\"] -datapath_only $read_clk_period\n"
        "    }\n"
        "}\n";
    auto withModule = [&](const std::string& m) {
        std::string s = script;
        for (auto pos = s.find("%M"); pos != std::string::npos; pos = s.find("%M"))
            s.replace(pos, 2, m);
        return s;
    };
    auto r = analyze(v, clocks + withModule("sync2"));
    CHECK(r.countCode("CON-UNSUPPORTED-COMMAND") == 0);
    CHECK(r.countCode("CON-PARSE") == 0);
    CHECK(r.countCode("CON-UNSUPPORTED-OPTION") == 0);
    for (const auto* pair : {"a/u_s0.s1", "b/u_s1.s1"}) {
        const std::string pr(pair);
        const auto slash = pr.find('/');
        const auto& p = r.path("top." + pr.substr(0, slash), "top." + pr.substr(slash + 1));
        CHECK(p.relation == clock::ClockRelation::Asynchronous);
        CHECK(std::ranges::any_of(p.notes, [](const std::string& n) { return n.find("set_max_delay -datapath_only") != std::string::npos; }));
    }
    // negative: the script finds no instance of another module: nothing is
    // constrained; only the instance query (without -quiet) warns, as in Vivado
    auto none = analyze(v, clocks + withModule("axis_async_fifo"));
    CHECK(none.path("top.a", "top.u_s0.s1").relation == clock::ClockRelation::Unknown);
    CHECK(none.countSeverity("CON-UNMATCHED", Severity::Warning) == 1);
}

TEST_CASE("A register timing exception covers every contributing source and destination bit", "[cdc][constraints]") {
    constexpr const char* design = R"(
        module top(input clk_a, clk_b, input [3:0] d, output reg [3:0] q, output reg [1:0] sparse);
            reg [3:0] sent;
            always @(posedge clk_a) sent <= d;
            always @(posedge clk_b) begin
                q <= sent;
                sparse <= {sent[0], sent[2] ^ sent[0]};
            end
        endmodule
    )";
    const std::string clocks = "create_clock -name a -period 10 [get_ports clk_a]\n"
                               "create_clock -name b -period 13 [get_ports clk_b]\n"
                               "set_input_delay -clock a 0 [get_ports d]\n";
    SECTION("one source bit leaves the remaining path uncovered") {
        const auto result = analyze(design, clocks +
            "set_false_path -from [get_cells {sent_reg[2]}] -to [get_cells q_reg]\n");
        const auto& path = result.path("top.sent", "top.q");
        CHECK(path.width == 4);
        CHECK(path.relation == clock::ClockRelation::Unknown);
        CHECK(path.timingException.empty());
    }
    SECTION("one destination pin leaves the remaining path uncovered") {
        const auto result = analyze(design, clocks +
            "set_max_delay -datapath_only 2.5 -from [get_cells sent_reg] -to [get_pins {q_reg[2]/D}]\n");
        const auto& path = result.path("top.sent", "top.q");
        CHECK(path.relation == clock::ClockRelation::Unknown);
        CHECK(path.timingException.empty());
    }
    SECTION("the complete bus and a sparse path keep their own exceptions") {
        const auto result = analyze(design, clocks +
            "set_false_path -from [get_cells sent_reg] -to [get_cells q_reg]\n"
            "set_max_delay -datapath_only 2.5 -from [get_cells {sent_reg[0] sent_reg[2]}] -to [get_cells sparse_reg]\n");
        CHECK(result.path("top.sent", "top.q").timingException.starts_with("set_false_path"));
        const auto& sparse = result.path("top.sent", "top.sparse");
        CHECK(sparse.relation == clock::ClockRelation::Asynchronous);
        CHECK(sparse.timingException.starts_with("set_max_delay"));
    }
}

TEST_CASE("An asynchronous reset group records a timing exception only if it covers every member", "[cdc][constraints]") {
    constexpr const char* design = R"(
        module top(input clk_a, clk_b, input d, output reg q0, q1);
            reg rst;
            always @(posedge clk_a) rst <= d;
            always @(posedge clk_b or posedge rst)
                if (rst) q0 <= 1'b0;
                else q0 <= d;
            always @(posedge clk_b or posedge rst)
                if (rst) q1 <= 1'b0;
                else q1 <= ~d;
        endmodule
    )";
    const std::string clocks = "create_clock -name a -period 10 [get_ports clk_a]\n"
                               "create_clock -name b -period 13 [get_ports clk_b]\n";
    const std::string first = "set_false_path -to [get_pins q0_reg/CLR]\n";
    const std::string second = GENERATE("", "set_false_path -to [get_pins q1_reg/CLR]\n",
                                        "set_false_path -to [get_pins {q0_reg/CLR q1_reg/CLR}]\n");
    const auto result = analyze(design, clocks + first + second);
    const auto group = std::ranges::find_if(result.cdc->paths, [](const auto& p) {
        return p.pin == Pin::AsyncReset;
    });
    REQUIRE(group != result.cdc->paths.end());
    REQUIRE(group->groupSize == 2);
    if (second.find("q0_reg") != std::string::npos) {
        CHECK(group->relation == clock::ClockRelation::Asynchronous);
        CHECK(group->timingException.find(":4)") != std::string::npos);
    }
    else {
        CHECK(group->relation == (second.empty() ? clock::ClockRelation::Unknown : clock::ClockRelation::Asynchronous));
        CHECK(group->timingException.empty());
        CHECK(std::ranges::any_of(group->notes, [](const auto& note) {
            return note.starts_with("different timing exceptions cover");
        }) == !second.empty());
    }
}

TEST_CASE("Instance pin exceptions cover register dependencies only through the selected branch", "[cdc][constraints]") {
    constexpr auto design = R"(
        module branch(input wire d, mask, output wire q);
            assign q = d ^ mask;
        endmodule
        module top(input clk_a, clk_b, d, m, output reg cap_left, cap_join);
            reg launch;
            wire lhs, rhs;
            always @(posedge clk_a) launch <= d;
            branch u_left(.d(launch), .mask(m), .q(lhs));
            branch u_right(.d(launch), .mask(m), .q(rhs));
            always @(posedge clk_b) begin
                cap_left <= lhs;
                cap_join <= lhs & rhs;
            end
        endmodule
    )";
    const bool bothBranches = GENERATE(false, true);
    std::string constraints = R"(
        create_clock -name A -period 10 [get_ports clk_a]
        create_clock -name B -period 13 [get_ports clk_b]
        set_input_delay -clock A 0 [get_ports d]
        set_input_delay -clock B 0 [get_ports m]
        set_false_path -from [get_pins u_left/d] -to [get_cells {cap_left_reg cap_join_reg}]
    )";
    if (bothBranches)
        constraints += "set_false_path -from [get_pins u_right/d] -to [get_cells cap_join_reg]\n";
    const auto result = analyze(design, constraints);
    const auto& paths = result.cdc->paths;
    REQUIRE(paths.size() == 2);
    const auto left = std::ranges::find(paths, "top.cap_left", &cdc::CdcPath::dstName);
    const auto join = std::ranges::find(paths, "top.cap_join", &cdc::CdcPath::dstName);
    REQUIRE(left != paths.end());
    REQUIRE(join != paths.end());
    CHECK(left->relation == clock::ClockRelation::Asynchronous);
    CHECK(left->timingException.starts_with("set_false_path"));
    CHECK(join->relation == (bothBranches ? clock::ClockRelation::Asynchronous : clock::ClockRelation::Unknown));
    CHECK(join->timingException.empty());
    CHECK(std::ranges::any_of(join->notes, [](const auto& note) {
        return note.starts_with("different timing exceptions cover");
    }) == bothBranches);
}

TEST_CASE("Timing exceptions distinguish data, enable and synchronous reset pins", "[cdc][constraints]") {
    constexpr const char* design = R"(
        module reg_controls(input C, D, CE, R, output reg Q);
            always @(posedge C) if (R) Q <= 1'b0; else if (CE) Q <= D;
        endmodule
        module top(input clk_a, clk_b, d, e, r, output q);
            reg data, enable, reset;
            always @(posedge clk_a) begin data <= d; enable <= e; reset <= r; end
            reg_controls dest(.C(clk_b), .D(data), .CE(enable), .R(reset), .Q(q));
        endmodule
    )";
    const std::string clocks = "create_clock -name a -period 10 [get_ports clk_a]\n"
                               "create_clock -name b -period 13 [get_ports clk_b]\n";
    const std::string pin = GENERATE("D", "CE", "R", "C", "Q");
    const auto result = analyze(design, clocks + "set_false_path -to [get_pins dest/Q_reg/" + pin + "]\n");
    const auto& data = result.path("top.data", "top.dest.Q");
    const auto& enable = result.path("top.enable", "top.dest.Q");
    const auto& reset = result.path("top.reset", "top.dest.Q");
    REQUIRE(data.pin == Pin::Data);
    REQUIRE(enable.pin == Pin::Enable);
    REQUIRE(reset.pin == Pin::SyncReset);
    CHECK(data.timingException.empty() == (pin != "D"));
    CHECK(enable.timingException.empty() == (pin != "CE"));
    CHECK(reset.timingException.empty() == (pin != "R"));
    CHECK(result.countCode("CON-UNMATCHED") == ((pin == "C" || pin == "Q") ? 1 : 0));
}

TEST_CASE("Asynchronous pin exceptions distinguish clear and preset on one register", "[cdc][constraints]") {
    constexpr const char* design = R"(
        module reset_controls(input C, CLR, PRE, output reg Q);
            always @(posedge C or posedge CLR or posedge PRE)
                if (CLR) Q <= 1'b0; else if (PRE) Q <= 1'b1; else Q <= 1'b0;
        endmodule
        module top(input clk_a, clk_b, d, p, output q);
            reg clear, preset;
            always @(posedge clk_a) begin clear <= d; preset <= p; end
            reset_controls dest(.C(clk_b), .CLR(clear), .PRE(preset), .Q(q));
        endmodule
    )";
    const std::string clocks = "create_clock -name a -period 10 [get_ports clk_a]\n"
                               "create_clock -name b -period 13 [get_ports clk_b]\n";
    const std::string pin = GENERATE("CLR", "PRE");
    const std::string selector = GENERATE_COPY("dest/Q_reg/" + pin, "dest/" + pin,
                                     "-of_objects [get_cells dest/Q_reg] -filter {REF_PIN_NAME == " + pin + "}");
    const auto result = analyze(design, clocks + "set_false_path -to [get_pins " + selector + "]\n");
    const auto& clear = result.path("top.clear", "top.dest.Q");
    const auto& preset = result.path("top.preset", "top.dest.Q");
    REQUIRE(clear.pin == Pin::AsyncReset);
    REQUIRE(preset.pin == Pin::AsyncReset);
    CHECK(clear.timingException.empty() == (pin != "CLR"));
    CHECK(preset.timingException.empty() == (pin != "PRE"));
}

TEST_CASE("A hierarchical timing exception follows the selected instance pin", "[cdc][constraints]") {
    constexpr const char* design = R"(
        module reg_controls(input C, D, CE, output reg Q);
            always @(posedge C) if (CE) Q <= D;
        endmodule
        module top(input clk_a, clk_b, d, output q);
            reg data;
            always @(posedge clk_a) data <= d;
            reg_controls dest(.C(clk_b), .D(data), .CE(data), .Q(q));
        endmodule
    )";
    const std::string clocks = "create_clock -name a -period 10 [get_ports clk_a]\n"
                               "create_clock -name b -period 13 [get_ports clk_b]\n";
    const std::string pin = GENERATE("D", "CE");
    const auto result = analyze(design, clocks + "set_false_path -to [get_pins dest/" + pin + "]\n");
    REQUIRE(result.cdc->paths.size() == 2);
    for (const auto& crossing : result.cdc->paths)
        CHECK(crossing.timingException.empty() == (crossing.pin != (pin == "D" ? Pin::Data : Pin::Enable)));
}

TEST_CASE("Reset pin roles follow the reset value of each selected register bit", "[cdc][constraints]") {
    constexpr const char* design = R"(
        module top(input clk_a, clk_b, d, input [1:0] data, output reg [1:0] q);
            reg reset;
            always @(posedge clk_a) reset <= d;
            always @(posedge clk_b or posedge reset)
                if (reset) q <= 2'b10;
                else q <= data;
        endmodule
    )";
    const std::string clocks = "create_clock -name a -period 10 [get_ports clk_a]\n"
                               "create_clock -name b -period 13 [get_ports clk_b]\n";
    const std::string filter = GENERATE("REF_PIN_NAME == CLR", "REF_PIN_NAME == PRE",
                                       "IS_PRESET || IS_CLEAR");
    const auto result = analyze(design, clocks +
        "set_false_path -to [get_pins -of_objects [get_cells q_reg] -filter {" + filter + "}]\n");
    const auto& reset = result.path("top.reset", "top.q");
    REQUIRE(reset.pin == Pin::AsyncReset);
    CHECK(result.countCode("CON-UNMATCHED") == 0);
    CHECK(reset.timingException.empty() == filter.starts_with("REF_PIN_NAME"));
}

TEST_CASE("Path exceptions: reset source hunted through the netlist, reset pins alone, clock-to-register, -quiet", "[cdc][constraints]") {
    constexpr const char* v = "module top(input clk_a, input clk_b, input rst_a, input d, output q, output r);\n"
                              "  reg a, s1, s2, x1, x2;\n"
                              "  reg rs1, rs2;\n"
                              "  always @(posedge clk_a) begin a <= d; x1 <= d; end\n"
                              "  always @(posedge clk_b) begin s1 <= a; s2 <= s1; x2 <= x1; end\n"
                              "  always @(posedge clk_b or posedge x1)\n"
                              "    if (x1) begin rs1 <= 1'b1; rs2 <= 1'b1; end else begin rs1 <= a; rs2 <= rs1; end\n"
                              "  assign q = s2 ^ x2;\n"
                              "  assign r = rs2;\n"
                              "endmodule\n";
    const std::string clocks = "create_clock -name clk_a -period 10 [get_ports clk_a]\n"
                               "create_clock -name clk_b -period 7 [get_ports clk_b]\n";
    // the "hunt down source" idiom of axis_async_fifo.tcl
    auto hunt = analyze(v, clocks + "set dest [get_cells s1_reg]\n"
                                    "set dest_pins [get_pins -of_objects $dest -filter {REF_PIN_NAME == D}]\n"
                                    "set net [get_nets -segments -of_objects $dest_pins]\n"
                                    "set source_pins [get_pins -of_objects $net -filter {IS_LEAF && DIRECTION == OUT}]\n"
                                    "set source [get_cells -of_objects $source_pins]\n"
                                    "set_max_delay -from $source -to $dest -datapath_only 7.0\n");
    CHECK(hunt.countCode("CON-UNMATCHED") == 0);
    CHECK(hunt.path("top.a", "top.s1").relation == clock::ClockRelation::Asynchronous);
    CHECK(hunt.path("top.x1", "top.x2").relation == clock::ClockRelation::Unknown); // not covered

    // reset pins alone (sync_reset.tcl): the asynchronous reset crossing
    // into rs1/rs2 is covered, the data crossing into rs1 is not
    auto rst = analyze(v, clocks + "set_false_path -to [get_pins -of_objects [get_cells {rs1_reg rs2_reg}] -filter {IS_PRESET || IS_RESET}]\n");
    const auto* resetPath = rst.find("top.x1", "top.rs1");
    REQUIRE(resetPath);
    CHECK(resetPath->pin == Pin::AsyncReset);
    CHECK(resetPath->relation == clock::ClockRelation::Asynchronous);
    CHECK(rst.path("top.a", "top.rs1").relation == clock::ClockRelation::Unknown);

    // -from a clock -to registers (the FIFO output register idiom)
    auto mixed = analyze(v, clocks + "set_false_path -from [get_clocks -of_objects [get_cells a_reg]] -to [get_cells {s1_reg x2_reg}]\n");
    CHECK(mixed.path("top.a", "top.s1").relation == clock::ClockRelation::Asynchronous);
    CHECK(mixed.path("top.x1", "top.x2").relation == clock::ClockRelation::Asynchronous);
    CHECK(mixed.path("top.a", "top.rs1").relation == clock::ClockRelation::Unknown); // not a named destination
    // negative: from the other clock
    auto other = analyze(v, clocks + "set_false_path -from [get_clocks clk_b] -to [get_cells s1_reg]\n");
    CHECK(other.path("top.a", "top.s1").relation == clock::ClockRelation::Unknown);

    // -quiet: an exception that matches nothing is noted, not warned
    auto quiet = analyze(v, clocks + "set_false_path -quiet -to [get_cells -hier -filter {nosuch_attr == TRUE}]\n"
                                     "set_false_path -to [get_cells -hier -filter {nosuch_attr == TRUE}]\n");
    CHECK(quiet.countCode("CON-UNSUPPORTED-OPTION") == 2);
    CHECK(quiet.countSeverity("CON-UNSUPPORTED-OPTION", Severity::Warning) == 1);
}

TEST_CASE("get_pins by name: PRE/CLR/D/CE/R/S pins of flip-flops", "[cdc][constraints]") {
    // ad_rst_constr.xdc: set_false_path -to [get_pins -hier *rst_sync_reg*/PRE]
    constexpr const char* v = "module top(input clk_a, input clk_b, input en, input d, output q, output r, output w);\n"
                              "  reg a, x1, s1, s2, e1;\n"
                              "  reg rst_sync, rst_sync_d, rs_clr;\n"
                              "  always @(posedge clk_a) begin a <= d; x1 <= d; end\n"
                              "  always @(posedge clk_b) begin s1 <= a; s2 <= s1; end\n"
                              "  always @(posedge clk_b) if (en) e1 <= a;\n"
                              "  always @(posedge clk_b or posedge x1)\n"
                              "    if (x1) begin rst_sync <= 1'b1; rst_sync_d <= 1'b1; end\n"
                              "    else begin rst_sync <= 1'b0; rst_sync_d <= rst_sync; end\n"
                              "  always @(posedge clk_b or posedge x1) if (x1) rs_clr <= 1'b0; else rs_clr <= 1'b1;\n"
                              "  assign q = s2 ^ e1;\n"
                              "  assign r = rst_sync_d;\n"
                              "  assign w = rs_clr;\n"
                              "endmodule\n";
    const std::string clocks = "create_clock -name clk_a -period 10 [get_ports clk_a]\n"
                               "create_clock -name clk_b -period 7 [get_ports clk_b]\n";
    auto pre = analyze(v, clocks + "set_false_path -to [get_pins -hier *rst_sync_reg*/PRE]\n");
    CHECK(pre.countCode("CON-UNMATCHED") == 0);
    const auto& resetGroup = pre.path("top.x1", "top.rst_sync");
    CHECK(std::ranges::find(resetGroup.groupMembers, std::string("top.rst_sync_d")) != resetGroup.groupMembers.end());
    CHECK(resetGroup.relation == clock::ClockRelation::Unknown); // the original pattern only names rst_sync
    CHECK(resetGroup.timingException.empty());

    auto both = analyze(v, clocks + "set_false_path -to [get_pins -hier *rst_sync*_reg/PRE]\n");
    CHECK(both.path("top.x1", "top.rst_sync").relation == clock::ClockRelation::Asynchronous);
    // negative: rs_clr is reset to 0, so its pin is CLR, not PRE
    CHECK(both.path("top.x1", "top.rs_clr").relation == clock::ClockRelation::Unknown);

    auto clr = analyze(v, clocks + "set_false_path -to [get_pins rs_clr_reg/CLR]\n");
    CHECK(clr.countCode("CON-UNMATCHED") == 0);
    CHECK(clr.path("top.x1", "top.rs_clr").relation == clock::ClockRelation::Asynchronous);
    // negative: the PRE pin of a cleared flop matches nothing
    auto none = analyze(v, clocks + "set_false_path -to [get_pins rs_clr_reg/PRE]\n");
    CHECK(none.countSeverity("CON-UNMATCHED", Severity::Warning) == 1);

    // D and CE: data endpoints
    auto data = analyze(v, clocks + "set_false_path -to [get_pins {s1_reg/D e1_reg/CE}]\n");
    CHECK(data.countCode("CON-UNMATCHED") == 0);
    CHECK(data.path("top.a", "top.s1").relation == clock::ClockRelation::Asynchronous);
    // negative: a D pin does not cover the asynchronous reset of the same flop
    auto d = analyze(v, clocks + "set_false_path -to [get_pins rst_sync_reg/D]\n");
    CHECK(d.path("top.x1", "top.rst_sync").relation == clock::ClockRelation::Unknown);
}

TEST_CASE("Quartus SDC: procedures over instances, max delays between registers, '-from *'", "[cdc][constraints]") {
    // the style of verilog-ethernet's syn/quartus/*.sdc
    constexpr const char* v = "module sync2(input clk, input d, output q);\n"
                              "  reg s1_reg, s2_reg;\n"
                              "  always @(posedge clk) begin s1_reg <= d; s2_reg <= s1_reg; end\n"
                              "  assign q = s2_reg;\n"
                              "endmodule\n"
                              "module top(input clk_a, input clk_b, input d, input e, output q0, output q1);\n"
                              "  reg a_reg, b_reg;\n"
                              "  always @(posedge clk_a) begin a_reg <= d; b_reg <= e; end\n"
                              "  sync2 u_s0 (.clk(clk_b), .d(a_reg), .q(q0));\n"
                              "  sync2 u_s1 (.clk(clk_b), .d(b_reg), .q(q1));\n"
                              "endmodule\n";
    const std::string clocks = "create_clock -period \"10.000 ns\" -name {clk_a} [get_ports {clk_a}]\n"
                               "create_clock -period 7 -name {clk_b} [get_ports {clk_b}]\n"
                               "derive_pll_clocks\n";
    auto r = analyze(v, clocks + "proc constrain_sync2_inst { inst src } {\n"
                                 "    puts \"Inserting timing constraints for sync2 instance $inst\"\n"
                                 "    if {[get_collection_size [get_registers -nowarn \"$inst|s1_reg\"]]} {\n"
                                 "        set_max_delay -from [get_registers \"$src\"] -to [get_registers \"$inst|s1_reg\"] 8.000\n"
                                 "    }\n"
                                 "}\n"
                                 "constrain_sync2_inst \"u_s0\" \"a_reg\"\n"
                                 "set_false_path -from * -to [get_registers \"u_s1|s1_reg\"]\n");
    CHECK(r.countCode("CON-UNKNOWN-COMMAND") == 0);
    CHECK(r.countCode("CON-UNMATCHED") == 0);
    CHECK(r.countCode("CON-PARSE") == 0);
    const auto& p0 = r.path("top.a_reg", "top.u_s0.s1_reg");
    CHECK(p0.relation == clock::ClockRelation::Asynchronous);
    CHECK(std::ranges::any_of(p0.notes, [](const std::string& n) { return n.find("set_max_delay") != std::string::npos; }));
    CHECK(r.path("top.b_reg", "top.u_s1.s1_reg").relation == clock::ClockRelation::Asynchronous);
    // negative: a Vivado-style max delay without -datapath_only still constrains nothing
    auto viv = analyze(v, clocks + "set_max_delay -from [get_cells a_reg_reg] -to [get_cells u_s0/s1_reg_reg] 8.0\n");
    CHECK(viv.path("top.a_reg", "top.u_s0.s1_reg").relation == clock::ClockRelation::Unknown);
    // negative: "-from * -to *" names nothing in particular: no exception
    auto all = analyze(v, clocks + "set_false_path -from * -to *\n");
    CHECK(all.path("top.a_reg", "top.u_s0.s1_reg").relation == clock::ClockRelation::Unknown);
}

TEST_CASE("Source-synchronous inputs: a virtual clock with the capture clock's period is not a crossing", "[cdc][constraints]") {
    constexpr const char* v = "module top(input rx_clk, input sys_clk, input [3:0] rxd, output reg [3:0] q, output reg [3:0] s);\n"
                              "  always @(posedge rx_clk) q <= rxd;\n"
                              "  always @(posedge sys_clk) s <= rxd;\n"
                              "endmodule\n";
    const std::string clocks = "create_clock -name rx_clk -period 8 [get_ports rx_clk]\n"
                               "create_clock -name sys_clk -period 10 [get_ports sys_clk]\n";
    // RGMII-style: input delays against a virtual copy of the receive clock
    auto r = analyze(v, clocks + "create_clock -name virt_rx -period 8.000\n"
                                 "set_input_delay -clock virt_rx -max 1.25 [get_ports {rxd[*]}]\n");
    CHECK_FALSE(r.hasPath("top.rxd", "top.q"));      // captured by rx_clk: timed by STA
    CHECK(r.hasPath("top.rxd", "top.s"));            // captured by sys_clk (10 ns): still a crossing
    CHECK(r.path("top.rxd", "top.s").relation == clock::ClockRelation::Unknown);
    CHECK(r.countCode("CDC-SOURCE-SYNC") == 1);
    // negative: a virtual clock with another period
    auto other = analyze(v, clocks + "create_clock -name virt_rx -period 5\n"
                                     "set_input_delay -clock virt_rx 1 [get_ports {rxd[*]}]\n");
    CHECK(other.hasPath("top.rxd", "top.q"));
    CHECK(other.countCode("CDC-SOURCE-SYNC") == 0);
    // negative: the designer declared the virtual clock asynchronous
    auto async = analyze(v, clocks + "create_clock -name virt_rx -period 8\n"
                                     "set_input_delay -clock virt_rx 1 [get_ports {rxd[*]}]\n"
                                     "set_clock_groups -asynchronous -group virt_rx -group rx_clk\n");
    CHECK(async.path("top.rxd", "top.q").relation == clock::ClockRelation::Asynchronous);
    CHECK(async.countCode("CDC-SOURCE-SYNC") == 0);
}


// ---------------------------------------------------------------------------
// Output ports timed against a clock (set_output_delay)
// ---------------------------------------------------------------------------

namespace {

constexpr const char* kOutputs = "module top(input clk_a, input clk_b, input d, input din_b,\n"
                                 "           output reg qa, output qb, output qc, output fwd, output feed);\n"
                                 "  reg rb; always @(posedge clk_b) rb <= d;\n"
                                 "  always @(posedge clk_a) qa <= d;\n"
                                 "  assign qb = rb;\n"
                                 "  assign qc = qa ^ rb;\n"
                                 "  assign fwd = clk_a;\n"
                                 "  assign feed = din_b;\n"
                                 "endmodule\n";

std::string outputSdc(const std::string& extra) {
    return "create_clock -name a -period 10 [get_ports clk_a]\n"
           "create_clock -name b -period 7 [get_ports clk_b]\n"
           "set_clock_groups -asynchronous -group a -group b\n" +
           extra;
}

std::size_t outputHits(const CdcRun& r) { return r.countCode("CDC-OUTPUT-CLOCK"); }

bool outputNamed(const CdcRun& r, std::string_view port) {
    return std::ranges::any_of(r.diags, [&](const Diagnostic& d) {
        return d.code == "CDC-OUTPUT-CLOCK" && d.message.find(port) != std::string::npos;
    });
}

} // namespace

TEST_CASE("Output ports driven by the clock they are timed against", "[cdc][outputs]") {
    // negative: qa is a register of clk_a, timed against a
    auto same = analyze(kOutputs, outputSdc("set_output_delay -clock a 1 [get_ports qa]\n"));
    CHECK(outputHits(same) == 0);
    // negative: a clock forwarded on a port (generated from clk_a) times data of clk_a
    auto fwd = analyze(kOutputs, outputSdc("create_generated_clock -name tx -source [get_ports clk_a] [get_ports fwd]\n"
                                           "set_output_delay -clock tx 1 [get_ports qa]\n"
                                           "set_output_delay -clock tx -clock_fall 1 [get_ports qa]\n"));
    CHECK(outputHits(fwd) == 0);
    // negative: a virtual clock with the period of the driver's clock (timed by STA as one clock)
    auto virt = analyze(kOutputs, outputSdc("create_clock -name va -period 10\n"
                                            "set_output_delay -clock va 1 [get_ports qa]\n"));
    CHECK(outputHits(virt) == 0);
    CHECK(virt.countCode("CDC-SOURCE-SYNC") == 1);
    // negative: exempted by set_false_path -to the port, or from the driver's clock
    auto fp = analyze(kOutputs, outputSdc("set_output_delay -clock a 1 [get_ports {qb qc}]\n"
                                          "set_false_path -to [get_ports qb]\n"
                                          "set_false_path -from [get_clocks b] -to [get_ports qc]\n"));
    CHECK(outputHits(fp) == 0);
}

TEST_CASE("Output ports driven asynchronously to their output delay clock", "[cdc][outputs]") {
    // positive: qb is a register of clk_b timed against a; qc mixes both clocks
    auto r = analyze(kOutputs, outputSdc("set_output_delay -clock a 1 [get_ports {qa qb qc}]\n"));
    CHECK(outputHits(r) == 1); // one message for the clock pair b -> a
    CHECK(outputNamed(r, "'top.qb'"));
    CHECK(outputNamed(r, "'top.qc'"));
    CHECK_FALSE(outputNamed(r, "'top.qa'"));
    CHECK(outputNamed(r, "(asynchronous)"));
    CHECK(r.cdc->stats.outputCrossings == 1);
    // positive: an input timed against b passed straight to an output timed against a
    auto feed = analyze(kOutputs, outputSdc("set_input_delay -clock b 1 [get_ports din_b]\n"
                                            "set_output_delay -clock a 1 [get_ports feed]\n"));
    CHECK(outputNamed(feed, "'top.feed'"));
    // negative: the same input without a clock domain is not checked
    auto nodom = analyze(kOutputs, outputSdc("set_output_delay -clock a 1 [get_ports feed]\n"));
    CHECK(outputHits(nodom) == 0);
    // positive: unrelated clocks (no constraint relates them) are reported as such
    auto unknown = analyze(kOutputs, "create_clock -name a -period 10 [get_ports clk_a]\n"
                                     "create_clock -name b -period 7 [get_ports clk_b]\n"
                                     "set_output_delay -clock a 1 [get_ports qb]\n");
    CHECK(outputNamed(unknown, "relation unknown"));
    // negative: ... unless unknown relations are assumed synchronous
    CdcOptions sync;
    sync.unknownRelation = UnknownRelationPolicy::AssumeSync;
    auto assumed = analyze(kOutputs,
                           "create_clock -name a -period 10 [get_ports clk_a]\n"
                           "create_clock -name b -period 7 [get_ports clk_b]\n"
                           "set_output_delay -clock a 1 [get_ports qb]\n",
                           sync);
    CHECK(outputHits(assumed) == 0);
    // a clock that does not exist
    auto missing = analyze(kOutputs, outputSdc("set_output_delay -clock nope 1 [get_ports qa]\n"));
    CHECK(outputNamed(missing, "unknown clock 'nope'"));
}

TEST_CASE("Bidirectional output delays require an internal drive path", "[cdc][outputs][sdc]") {
    const std::string drive = GENERATE("", "assign io = 1'bz;", "assign io = oe ? tx : 1'bz;");
    const std::string design = "module top(input clk_a, clk_b, d, oe, inout wire io, output reg captured);\n"
                               "  reg tx;\n"
                               "  always @(posedge clk_a) tx <= d;\n"
                               "  always @(posedge clk_b) captured <= io;\n" + drive + "\n"
                               "endmodule\n";
    const auto result = analyze(design, outputSdc(
        "set_input_delay -clock a 0 [get_ports {d oe io}]\n"
        "set_output_delay -clock b 0 [get_ports io]\n"));
    REQUIRE(result.cdc->paths.size() == 1);
    CHECK(result.cdc->paths.front().srcName == "top.io");
    CHECK(result.cdc->paths.front().dstName == "top.captured");
    const bool canDrive = drive.find("tx") != std::string::npos;
    REQUIRE(result.cdc->outputs.size() == (canDrive ? 1 : 0));
    if (canDrive) {
        const auto& crossing = result.cdc->outputs.front();
        CHECK(crossing.ports == std::vector<std::string>{"top.io"});
        CHECK(std::ranges::find(crossing.sources, "top.tx") != crossing.sources.end());
    }
}

TEST_CASE("XDC input collections do not assign an external data clock to clock ports", "[cdc][sdc]") {
    constexpr auto design = R"(
        module top(input clk_a, clk_b, d, output reg q);
            always @(posedge clk_b) q <= clk_a ^ d;
        endmodule
    )";
    const auto result = analyze(design, outputSdc("set_input_delay -clock b 0 [all_inputs]\n"));
    REQUIRE(result.cdc->paths.size() == 1);
    CHECK(result.path("top.clk_a", "top.q").srcClockName == "a");
    CHECK(result.cdc->stats.excludedNoDomainSources == 0);
}

TEST_CASE("Output false paths match the contributing source bits", "[cdc][outputs][sdc]") {
    constexpr const char* design = R"(
        module pass(input [2:0] d, output [2:0] q);
            assign q = d;
        endmodule
        module top(input clk_a, clk_b, input [2:0] d, output [2:0] q, output sparse, dense);
            pass child(d, q);
            assign sparse = d[0] ^ d[2];
            assign dense = ^d;
        endmodule
    )";
    const auto sdc = outputSdc("set_input_delay -clock a 1 [get_ports d]\n"
                               "set_output_delay -clock b 1 [get_ports {q sparse dense}]\n"
                               "set_false_path -from [get_ports {d[0]}] -to [get_ports {q sparse dense}]\n");
    const auto low = analyze(design, sdc);
    CHECK_FALSE(outputNamed(low, "'top.q[0]'"));
    CHECK(outputNamed(low, "'top.q[1]'"));
    CHECK(outputNamed(low, "'top.q[2]'"));
    CHECK(outputNamed(low, "'top.sparse'"));
    CHECK(outputNamed(low, "'top.dense'"));

    const auto outer = analyze(design, sdc +
        "set_false_path -from [get_ports {d[2]}] -to [get_ports {q sparse dense}]\n");
    CHECK_FALSE(outputNamed(outer, "'top.q[0]'"));
    CHECK(outputNamed(outer, "'top.q[1]'"));
    CHECK_FALSE(outputNamed(outer, "'top.q[2]'"));
    CHECK_FALSE(outputNamed(outer, "'top.sparse'"));
    CHECK(outputNamed(outer, "'top.dense'"));

    const auto full = analyze(design, sdc + "set_false_path -from [get_ports d] -to [get_ports {q sparse dense}]\n");
    CHECK(outputHits(full) == 0);
}

TEST_CASE("Input delays assign clocks per bit through aliases to outputs and registers", "[cdc][outputs][sdc]") {
    constexpr const char* design = R"(
        module wire_bus(input [7:5] d, output [2:0] q);
            assign q = d;
        endmodule
        module top(input clk_a, clk_b, input [7:5] din, output [2:0] q, output reg [2:0] captured);
            wire_bus alias_bus(.d(din), .q(q));
            always @(posedge clk_b) captured <= q;
        endmodule
    )";
    const auto sdc = outputSdc("set_input_delay -clock a 0 [get_ports {din[5] din[7]}]\n"
                               "set_output_delay -clock b 0 [get_ports q]\n");
    const std::string sameClock = GENERATE("", "set_input_delay -clock b 0 [get_ports {din[6]}]\n");
    const auto result = analyze(design, sdc + sameClock);
    REQUIRE(result.cdc->outputs.size() == 1);
    const auto& output = result.cdc->outputs.front();
    CHECK(output.srcClock == "a");
    CHECK(output.ports == std::vector<std::string>{"top.q[0]", "top.q[2]"});
    REQUIRE(result.cdc->paths.size() == 1);
    const auto& path = result.cdc->paths.front();
    CHECK(path.srcName == "top.{din[7], din[5]}");
    CHECK(path.width == 2);
    CHECK(path.dstBits == std::vector<std::uint32_t>{0, 2});
    CHECK(result.cdc->stats.excludedNoDomainSources == (sameClock.empty() ? 1 : 0));
}

TEST_CASE("A repeated delay replaces only the selected port bits", "[cdc][outputs][sdc]") {
    constexpr const char* design = R"(
        module top(input clk_a, clk_b, input [1:0] d, output [1:0] q, output twin, output reg [1:0] captured);
            assign q = d;
            assign twin = d[0];
            always @(posedge clk_b) captured <= d;
        endmodule
    )";
    const auto allPorts = outputSdc("set_input_delay -clock a 0 [get_ports d]\n"
                                    "set_output_delay -clock b 0 [get_ports q]\n");
    const std::string modifier = GENERATE("", "-add_delay ");
    const auto result = analyze(design, allPorts +
        "set_input_delay " + modifier + "-clock b 0 [get_ports {d[0]}]\n");
    REQUIRE(result.cdc->outputs.size() == 1);
    std::vector<std::uint32_t> destinationBits;
    for (const auto& path : result.cdc->paths) {
        CHECK(path.srcClockName == "a");
        destinationBits.insert(destinationBits.end(), path.dstBits.begin(), path.dstBits.end());
    }
    std::ranges::sort(destinationBits);
    CHECK(destinationBits == (modifier.empty() ? std::vector<std::uint32_t>{1} : std::vector<std::uint32_t>{0, 1}));
    CHECK(result.cdc->outputs.front().ports ==
          (modifier.empty() ? std::vector<std::string>{"top.q[1]"} : std::vector<std::string>{"top.q[0]", "top.q[1]"}));

    const auto output = analyze(design, allPorts +
        "set_output_delay " + modifier + "-clock a 0 [get_ports {q[0] q[0]}]\n");
    REQUIRE(output.cdc->outputs.size() == 1);
    CHECK(output.cdc->outputs.front().ports == result.cdc->outputs.front().ports);

    const auto alias = analyze(design, allPorts +
        "set_output_delay -clock b 0 [get_ports twin]\n"
        "set_output_delay -clock a 0 [get_ports {q[0]}]\n");
    REQUIRE(alias.cdc->outputs.size() == 2);
    CHECK(alias.cdc->outputs[0].ports == std::vector<std::string>{"top.q[1]"});
    CHECK(alias.cdc->outputs[1].ports == std::vector<std::string>{"top.twin"});
}

TEST_CASE("Quartus and XDC port delays use their respective min and max replacement rules", "[cdc][outputs][sdc]") {
    constexpr const char* design = R"(
        module top(input clk_a, clk_b, d, output reg q);
            always @(posedge clk_b) q <= d;
        endmodule
    )";
    const bool quartus = GENERATE(false, true);
    const auto sdc = outputSdc("set_input_delay -min -clock a 0 [get_ports d]\n"
                               "set_input_delay -min -clock b -add_delay 0 [get_ports d]\n"
                               "set_input_delay -max -clock b 1 [get_ports d]\n"
                               "set_output_delay -min -clock a 0 [get_ports q]\n"
                               "set_output_delay -min -clock b -add_delay 0 [get_ports q]\n"
                               "set_output_delay -max -clock b 1 [get_ports q]\n");
    const auto result = analyze(design, sdc + (quartus ? "derive_clock_uncertainty\n" : ""));
    if (quartus) {
        CHECK(result.cdc->paths.empty());
        CHECK(result.cdc->outputs.empty());
    }
    else {
        REQUIRE(result.cdc->paths.size() == 1);
        REQUIRE(result.cdc->outputs.size() == 1);
        CHECK(result.cdc->paths.front().srcClockName == "a");
        CHECK(result.cdc->outputs.front().outClock == "a");
    }
}

TEST_CASE("Output delay replacement separates data transitions from the reference clock edge", "[cdc][outputs][sdc]") {
    const auto sdc = outputSdc("set_output_delay -max -rise -clock b 1 [get_ports qa]\n"
                               "set_output_delay -max -fall -clock b 1 [get_ports qa]\n"
                               "set_output_delay -min -clock b 0 [get_ports qa]\n"
                               "set_output_delay -max -rise -clock [get_clocks -of_objects [get_ports clk_b]] 2 [get_ports qa]\n"
                               "set_output_delay -max -clock_fall -add_delay -clock b 2 [get_ports qa]\n");
    const auto ddr = analyze(kOutputs, sdc);
    std::vector<std::uint32_t> lines;
    for (const auto& output : ddr.cdc->outputs)
        lines.push_back(output.loc.line);
    CHECK(lines == std::vector<std::uint32_t>{5, 6, 7, 8});

    const auto replaced = analyze(kOutputs, sdc + "set_output_delay -max -clock b 3 [get_ports qa]\n");
    lines.clear();
    for (const auto& output : replaced.cdc->outputs)
        lines.push_back(output.loc.line);
    CHECK(lines == std::vector<std::uint32_t>{6, 9});
}

TEST_CASE("Quartus delay replacement distinguishes clock pins on a shared clock net", "[cdc][outputs][sdc]") {
    constexpr const char* design = R"(
        module top(input clk_a, clk_b, d, output reg q, sa, sb);
            always @(posedge clk_a) q <= d;
            always @(posedge clk_b) begin
                sa <= d;
                sb <= ~d;
            end
        endmodule
    )";
    const auto sdc = outputSdc("derive_clock_uncertainty\n"
                               "set_output_delay -clock b -reference_pin [get_pins sa_reg/C] -min 0 [get_ports q]\n");
    const auto same = analyze(design, sdc +
        "set_output_delay -clock b -reference_pin [get_pins sa_reg/C] -max 1 [get_ports q]\n");
    CHECK(same.cdc->outputs.size() == 2);
    const auto changed = analyze(design, sdc +
        "set_output_delay -clock b -reference_pin [get_pins sb_reg/C] -max 1 [get_ports q]\n");
    CHECK(changed.cdc->outputs.size() == 1);
    const auto added = analyze(design, sdc +
        "set_output_delay -clock b -reference_pin [get_pins sb_reg/C] -add_delay -max 1 [get_ports q]\n");
    CHECK(added.cdc->outputs.size() == 2);
}

TEST_CASE("Whole-cell cones retain interior input clock groups and exact timing exceptions", "[cdc][outputs][sdc]") {
    constexpr const char* design = R"(
        module top(input clk_a, clk_b, clk_c, input [3:0] din, output reduced, output reg captured);
            assign reduced = ^din;
            always @(posedge clk_b) captured <= reduced;
        endmodule
    )";
    const auto clocks = outputSdc("create_clock -name c -period 13 [get_ports clk_c]\n"
                                  "set_clock_groups -asynchronous -group a -group b -group c\n"
                                  "set_input_delay -clock a 0 [get_ports {din[0] din[3]}]\n"
                                  "set_input_delay -clock b 0 [get_ports {din[1]}]\n"
                                  "set_input_delay -clock c 0 [get_ports {din[2]}]\n"
                                  "set_output_delay -clock b 0 [get_ports reduced]\n");
    const auto result = analyze(design, clocks);
    REQUIRE(result.cdc->paths.size() == 2);
    REQUIRE(result.cdc->outputs.size() == 2);
    CHECK(result.path("top.{din[3], din[0]}", "top.captured").width == 2);
    CHECK(result.path("top.din[2]", "top.captured").srcClockName == "c");
    for (const auto& output : result.cdc->outputs) {
        CHECK((output.srcClock == "a" || output.srcClock == "c"));
        CHECK(output.ports == std::vector<std::string>{"top.reduced"});
    }
    const auto scoped = analyze(design, clocks +
        "set_false_path -from [get_ports {din[0] din[3]}] -to [get_ports reduced]\n"
        "set_false_path -from [get_ports {din[0] din[3]}] -to [get_pins captured_reg/D]\n");
    REQUIRE(scoped.cdc->outputs.size() == 1);
    CHECK(scoped.cdc->outputs.front().srcClock == "c");
    CHECK_FALSE(scoped.path("top.{din[3], din[0]}", "top.captured").timingException.empty());
    CHECK(scoped.path("top.din[2]", "top.captured").timingException.empty());
}

TEST_CASE("A register and its top-level output are different path exception endpoints", "[cdc][outputs][sdc]") {
    constexpr const char* design = R"(
        module top(input clk_a, clk_b, d, output reg q);
            reg sent;
            always @(posedge clk_b) sent <= d;
            always @(posedge clk_a) q <= sent;
        endmodule
    )";
    const auto sdc = outputSdc("set_input_delay -clock b 1 [get_ports d]\n"
                               "set_output_delay -clock b 1 [get_ports q]\n");
    const std::string target = GENERATE("[get_pins q_reg/D]", "[get_cells q_reg]", "[get_ports q]");
    const auto result = analyze(design, sdc + "set_false_path -to " + target + "\n");
    const bool port = target == "[get_ports q]";
    REQUIRE(result.cdc->paths.size() == 1);
    CHECK(result.cdc->paths.front().timingException.empty() == port);
    CHECK(outputNamed(result, "'top.q'") == !port);
}

TEST_CASE("Output false paths can select a source clock by its design objects", "[cdc][outputs][sdc]") {
    const auto sdc = outputSdc("set_output_delay -clock a 1 [get_ports qb]\n");
    const std::string source = GENERATE("clk_a", "clk_b");
    const auto r = analyze(kOutputs, sdc +
        "set_false_path -from [get_clocks -of_objects [get_ports " + source + "]] -to [get_ports qb]\n");
    CHECK(outputNamed(r, "'top.qb'") == (source == "clk_a"));
}

TEST_CASE("x && 0 is no combinational path: no loop through it", "[cdc][seqgraph]") {
    // BrianHG DDR3: busy[x] = busy_e[x] ^ (ena[x] && TOGGLE[x]) with TOGGLE[x] = 0, ena = f && !busy
    auto design = [](const char* tog) {
        return std::string("module c #(parameter [1:0] TOG = ") + tog +
               ") (input clk, input [1:0] ena, output [1:0] busy);\n"
               "  reg [1:0] b_e;\n"
               "  always @(posedge clk) b_e <= ena;\n"
               "  genvar x;\n"
               "  generate for (x = 0; x < 2; x = x + 1) begin : g\n"
               "    assign busy[x] = b_e[x] ^ (ena[x] && TOG[x]);\n"
               "  end endgenerate\n"
               "endmodule\n"
               "module top(input clk_a, input f, output w);\n"
               "  wire [1:0] ena; wire [1:0] busy;\n"
               "  assign ena[0] = f && !busy[0];\n"
               "  assign ena[1] = f || 1'b1;\n" // || with a true constant: 1
               "  assign w = ena[0];\n"
               "  c u (.clk(clk_a), .ena(ena), .busy(busy));\n"
               "endmodule\n";
    };
    auto r = analyze(design("2'b10"), "");
    CHECK(r.countCode("GR-COMB-LOOP") == 0);
    // negative: with TOG[0] = 1 the loop is real
    auto l = analyze(design("2'b01"), "");
    CHECK(l.countCode("GR-COMB-LOOP") == 1);
}

TEST_CASE("A first synchronizer stage read by parallel chains qualifies data behind each", "[cdc][sync]") {
    // BrianHG DDR3: the video sync generator's output runs into the delay pipes of two line
    // buffers; the chain was followed into the first one only, so only it qualified its reads
    const char* src = "module top(input clk_a, input clk_b, input [7:0] d, input v, output reg [7:0] q0,\n"
                      "           output reg [7:0] q1, output reg [7:0] q2);\n"
                      "  reg [7:0] data; reg valid, v1, a2, a3, b2, b3, c2;\n"
                      "  always @(posedge clk_a) begin data <= d; valid <= v; end\n"
                      "  always @(posedge clk_b) begin v1 <= valid; a2 <= v1; a3 <= a2; b2 <= v1; b3 <= b2;\n"
                      "                                c2 <= v1; end\n"
                      "  always @(posedge clk_b) if (a3) q0 <= data;\n"
                      "  always @(posedge clk_b) if (b3) q1 <= data;\n"
                      "  always @(posedge clk_b) if (c2) q2 <= data;\n"
                      "endmodule\n";
    auto r = analyze(src);
    CHECK(r.path("top.data", "top.q0").syncType == SyncType::QualifiedData);
    CHECK(r.path("top.data", "top.q1").syncType == SyncType::QualifiedData);
    // negative: c2 is a single register behind the first stage, not a parallel chain
    CHECK(r.path("top.data", "top.q2").syncType != SyncType::QualifiedData);
    CHECK(r.path("top.data", "top.q2").status != AnalysisStatus::Safe);
}

TEST_CASE("Memory writes: the data and index cone is shared by the bits of the write", "[cdc][seqgraph][memory]") {
    // taxi cndm: FIFOs of up to 4096 bits whose write logic (data, index) every bit reads;
    // the cone of the shared inputs is built once per write cell, with the same sources
    auto r = analyze("module top(input clk_a, input clk_b, input [7:0] d, input [2:0] a, input [2:0] ra,\n"
                     "           input we, output reg [7:0] q, output reg [7:0] k);\n"
                     "  reg [7:0] dr; reg [2:0] ar;\n"
                     "  always @(posedge clk_a) begin dr <= d; ar <= a; end\n"
                     "  reg [7:0] mem [0:7];\n"
                     "  reg [7:0] cmem [0:7];\n"
                     "  always @(posedge clk_b) if (we) mem[ar] <= dr;\n"   // data and index from clk_a
                     "  always @(posedge clk_b) if (we) cmem[3'd2] <= d;\n"  // a constant index, input data
                     "  always @(posedge clk_b) begin q <= mem[ra]; k <= cmem[ra]; end\n"
                     "endmodule\n");
    const auto& data = r.path("top.dr", "top.mem");
    const auto& index = r.path("top.ar", "top.mem");
    CHECK_FALSE(data.throughSelect);
    CHECK(index.throughSelect); // the index selects the element written
    // negative: nothing from clk_a reaches the memory written with a constant index
    CHECK_FALSE(r.hasPath("top.dr", "top.cmem"));
    CHECK_FALSE(r.hasPath("top.ar", "top.cmem"));
}

TEST_CASE("Initialized wire ROM preserves address and gating CDC sources", "[cdc][seqgraph][rom]") {
    std::string rtl = R"(
module top(input clk_a, clk_b, input [5:0] d, input en, output reg [7:0] q);
reg [5:0] address;
reg gate;
always @(posedge clk_a) begin address <= d; gate <= en; end
wire [7:0] value = gate ? lut[address] : 8'b0;
always @(posedge clk_b) q <= value;
wire [7:0] lut [0:31] = '{
)";
    for (unsigned i = 0; i < 32; ++i)
        rtl += (i ? "," : "") + std::string("8'd") + std::to_string((i * i) % 256);
    rtl += "};\nendmodule\n";
    const auto variable = analyze(rtl);
    CHECK(variable.hasPath("top.address", "top.q"));
    CHECK(variable.hasPath("top.gate", "top.q"));
    CHECK(variable.cdc->stats.paths == 2);
    // A literal address must not create a crossing from the unused address register.
    rtl.replace(rtl.find("lut[address]"), std::string("lut[address]").size(), "lut[3]");
    const auto literal = analyze(rtl);
    CHECK_FALSE(literal.hasPath("top.address", "top.q"));
    CHECK(literal.hasPath("top.gate", "top.q"));
    CHECK(literal.cdc->stats.paths == 1);
}

TEST_CASE("Fixed hierarchical memory readers resolve signed indices per instance", "[cdc][seqgraph][memory]") {
    const auto r = analyze(R"(
module reader(input clk, input signed [3:0] idx, input [3:0] data, output reg [1:0] q);
  wire [1:0] words [-1:-2];
  assign words[-1] = data[3:2];
  assign words[-2] = data[1:0];
  always @(posedge clk) q <= words[idx];
endmodule
module top(input clk_a, clk_b, input [3:0] d, output [1:0] upper, lower);
  reg [3:0] data;
  always @(posedge clk_a) data <= d;
  reader hi(.clk(clk_b), .idx(-4'sd1), .data(data), .q(upper));
  reader lo(.clk(clk_b), .idx(-4'sd2), .data(data), .q(lower));
endmodule
)");
    REQUIRE(r.cdc->paths.size() == 2);
    const auto& hi = r.path("top.data", "top.hi.q");
    const auto& lo = r.path("top.data", "top.lo.q");
    CHECK(hi.srcBitLo == 2);
    CHECK(hi.srcBitHi == 3);
    CHECK(lo.srcBitLo == 0);
    CHECK(lo.srcBitHi == 1);
    CHECK_FALSE(hi.throughSelect);
    CHECK_FALSE(lo.throughSelect);
    CHECK(hi.fingerprintVerified);
    CHECK(lo.fingerprintVerified);
}

TEST_CASE("Fixed packed part-selects preserve the correct in-range bit positions", "[cdc][seqgraph][select]") {
    struct Case {
        const char* range;
        const char* selection;
        const char* address;
        bool signedAddress;
        unsigned sourceFirst;
        unsigned sourceLast;
        std::vector<std::uint32_t> destinationBits;
        const char* boundsDiagnostic;
    };
    for (const Case& c : {
             Case{"[3:0]", "idx +: 2", "3'd3", false, 3, 3, {0}, "CDC-INDEX-OUT-OF-RANGE"},
             Case{"[3:0]", "idx +: 2", "-3'sd1", true, 0, 0, {1}, "CDC-INDEX-OUT-OF-RANGE"},
             Case{"[3:0]", "idx -: 2", "3'd0", false, 0, 0, {1}, "CDC-INDEX-OUT-OF-RANGE"},
             Case{"[0:3]", "idx +: 2", "3'd3", false, 0, 0, {1}, "CDC-INDEX-OUT-OF-RANGE"},
             Case{"[0:3]", "idx -: 2", "3'd0", false, 3, 3, {0}, "CDC-INDEX-OUT-OF-RANGE"},
             Case{"[3:0]", "4:3", "3'd0", false, 3, 3, {0}, nullptr},
             Case{"[3:0]", "idx -: 2", "3'd3", false, 2, 3, {0, 1}, nullptr},
             Case{"[0:3]", "idx +: 2", "3'd7", false, 0, 0, {}, "CDC-INDEX-OUT-OF-RANGE"},
             Case{"[3:0]", "idx +: 2", "3'bx01", false, 0, 0, {}, "CDC-INDEX-NONBINARY"},
         }) {
        CAPTURE(c.range, c.selection, c.address);
        const std::string addressType = c.signedAddress ? "signed [2:0]" : "[2:0]";
        const auto r = analyze(std::string("module reader(input clk, input ") + c.range + " values, input " +
            addressType + " idx, output reg [1:0] q);\n"
            "  always @(posedge clk) q <= values[" + c.selection + "];\n"
            "endmodule\n"
            "module top(input clk_a, clk_b, input [3:0] d, output [1:0] q);\n"
            "  reg [3:0] data; always @(posedge clk_a) data <= d;\n"
            "  reader u(.clk(clk_b), .values(data), .idx(" + c.address + "), .q(q));\n"
            "endmodule\n");
        REQUIRE(r.cdc);
        if (c.boundsDiagnostic)
            CHECK(r.countCode(c.boundsDiagnostic) == 1);
        else
            CHECK(r.countCode("CDC-INDEX-OUT-OF-RANGE") == 0);
        if (c.destinationBits.empty()) {
            CHECK(r.cdc->paths.empty());
            continue;
        }
        REQUIRE(r.cdc->paths.size() == 1);
        const auto& path = r.path("top.data", "top.u.q");
        CHECK(path.srcBitLo == c.sourceFirst);
        CHECK(path.srcBitHi == c.sourceLast);
        CHECK(path.dstBits == c.destinationBits);
    }

    const auto paired = analyze(R"(
module reader(input clk, input [3:0] values, input [2:0] idx, output reg [1:0] up, down);
  always @(posedge clk) begin up <= values[idx +: 2]; down <= values[idx -: 2]; end
endmodule
module top(input clk_a, clk_b, input [3:0] d, output [1:0] up, down);
  reg [3:0] data;
  always @(posedge clk_a) data <= d;
  reader u(.clk(clk_b), .values(data), .idx(3'd2), .up(up), .down(down));
endmodule
)");
    REQUIRE(paired.cdc->paths.size() == 2);
    CHECK(paired.path("top.data", "top.u.up").srcBitLo == 2);
    CHECK(paired.path("top.data", "top.u.up").srcBitHi == 3);
    CHECK(paired.path("top.data", "top.u.down").srcBitLo == 1);
    CHECK(paired.path("top.data", "top.u.down").srcBitHi == 2);
}

TEST_CASE("Resolved internal tri bus retains every child driver", "[cdc][seqgraph][tristate]") {
    std::string source = R"(
module source(input clk, input d, input en, output bus);
  reg a;
  always @(posedge clk) a <= d;
  assign bus = en ? a : 1'bz;
endmodule
module top(input clk_a, clk_b, input [23:0] d, en, output reg q);
  tri0 bus;
)";
    if (GENERATE(false, true))
        source.replace(source.find("output bus"), std::string("output bus").size(), "inout bus");
    for (unsigned i = 0; i < 24; ++i)
        source += "source s" + std::to_string(i) + "(clk_a, d[" + std::to_string(i) + "], en[" +
                  std::to_string(i) + "], bus);\n";
    source += "always @(posedge clk_b) q <= bus;\nendmodule\n";
    auto a = analyze(source);
    CHECK(a.countCode("IR-MULTIDRIVER") == 0);
    REQUIRE(a.cdc->paths.size() == 24);
    for (unsigned i = 0; i < 24; ++i)
        CHECK(a.hasPath("top.s" + std::to_string(i) + ".a", "top.q"));
}


TEST_CASE("Resolved bus overlaps preserve bit positions and ignore constant-only bits", "[cdc][seqgraph][tristate]") {
    auto b = test::buildDesign(R"(
module top(input clk_a, clk_b, input [1:0] da, db, output reg [3:0] q);
  reg [1:0] a, b;
  always @(posedge clk_a) begin a <= da; b <= db; end
  tri1 [3:0] bus;
  assign bus = 4'b000z;
  assign bus[1:0] = a;
  assign bus[2:1] = b;
  always @(posedge clk_b) q <= bus;
endmodule
)", "top");
    graph::DesignView view(*b.design);
    CollectingDiagnosticSink sink;
    SeqGraph sg(view, sink);
    auto reg = [&](std::string_view name) {
        const auto [inst, r] = test::findRegister(*b.design, name);
        return view.globalRegister(inst, r);
    };
    const auto a = SeqGraph::registerNode(reg("top.a"));
    const auto bb = SeqGraph::registerNode(reg("top.b"));
    const auto q = sg.pinBits(reg("top.q"), Pin::Data);
    REQUIRE(q.size() == 4);
    ConeEntry scratch;
    const auto bit0 = sg.entries(q[0], scratch);
    REQUIRE(bit0.size() == 1);
    CHECK(bit0[0].node == a);
    CHECK(bit0[0].lo == 0);
    CHECK(bit0[0].hi == 0);
    const auto bit1 = sg.entries(q[1], scratch);
    REQUIRE(bit1.size() == 2);
    for (const auto& e : bit1) {
        CHECK((e.node == a || e.node == bb));
        CHECK(e.lo == (e.node == a ? 1u : 0u));
        CHECK(e.hi == e.lo);
    }
    const auto bit2 = sg.entries(q[2], scratch);
    REQUIRE(bit2.size() == 1);
    CHECK(bit2[0].node == bb);
    CHECK(bit2[0].lo == 1);
    CHECK(bit2[0].hi == 1);
    CHECK(sg.entries(q[3], scratch).empty());
}


TEST_CASE("Resolved child inout keeps its undriven input bits connected", "[cdc][seqgraph][tristate]") {
    const auto a = analyze(R"(
module reader(input clk_a, clk_b, d, inout [2:0] bus, output reg q);
  reg a;
  always @(posedge clk_a) a <= d;
  assign bus[0] = a;
  always @(posedge clk_b) q <= bus[2];
endmodule
module driver(input clk, d, inout [2:0] bus);
  reg b;
  always @(posedge clk) b <= d;
  assign bus[1] = b;
endmodule
module top(input clk_a, clk_b, input [2:0] d, output q);
  tri0 [2:0] bus;
  reg c;
  always @(posedge clk_a) c <= d[2];
  assign bus[2] = c;
  reader r(clk_a, clk_b, d[0], bus, q);
  driver s(clk_a, d[1], bus);
endmodule
)");
    CHECK(a.countCode("IR-MULTIDRIVER") == 0);
    CHECK(a.cdc->stats.combLoops == 0);
    REQUIRE(a.cdc->paths.size() == 1);
    CHECK(a.hasPath("top.c", "top.r.q"));
    CHECK_FALSE(a.hasPath("top.r.a", "top.r.q"));
    CHECK_FALSE(a.hasPath("top.s.b", "top.r.q"));
}

TEST_CASE("Data chain recognition retains long outputs and an honest bound", "[cdc][depth]") {
    for (unsigned depth : {7U, 8U, 9U, 16U, 64U, 65U}) {
        for (bool enabled : {false, true}) {
            CAPTURE(depth, enabled);
            std::string rtl = "module top(input clk_a,clk_b,d,en,output y);reg a;reg ";
            for (unsigned stage = 0; stage < depth; ++stage)
                rtl += (stage ? "," : "") + std::string("r") + std::to_string(stage);
            rtl += ";always @(posedge clk_a)a<=d;";
            for (unsigned stage = 0; stage < depth; ++stage)
                rtl += "always @(posedge clk_b)" + std::string(enabled && stage == 8 ? "if(en)" : "") +
                       "r" + std::to_string(stage) + "<=" + (stage ? "r" + std::to_string(stage - 1) : "a") + ";";
            rtl += "assign y=r" + std::to_string(depth - 1) + ";endmodule";
            const auto result = analyze(rtl, "create_clock -name A -period 10 [get_ports clk_a]\n"
                "create_clock -name B -period 13 [get_ports clk_b]\n"
                "set_clock_groups -asynchronous -group A -group B\n"
                "set_input_delay -clock A 0 [get_ports d]\nset_input_delay -clock B 0 [get_ports en]\n");
            const auto& path = result.path("top.a", "top.r0");
            const auto expected = enabled && depth > 8 ? 8U : std::min(depth, 64U);
            CHECK(path.syncStages == expected);
            const auto* limit = result.cdc->dataRecognitionLimitFor(path);
            CHECK(bool(limit) == (depth > 64 && !enabled));
            if (limit) {
                CHECK(limit->lastStage == "top.r63");
                CHECK(limit->nextStage == "top.r64");
                CHECK(path.syncStatus == SyncStatus::ProtocolUnverified);
            }
            const auto* output = result.cdc->observedOutputFor(path);
            if (depth <= expected) {
                REQUIRE(output);
                CHECK(output->stages.size() == depth);
            } else {
                CHECK_FALSE(output);
            }
        }
    }
}
