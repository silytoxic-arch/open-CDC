// Stage 6: CDC schematic model and layered layout (Qt-free).

#include "schematic/Schematic.h"

#include "../cdc/CdcTestUtil.h"

#include <cmath>
#include <initializer_list>

using namespace opencdc;
using namespace opencdc::cdc;
using namespace opencdc::schematic;
using namespace opencdc::test::cdc;

namespace {

bool near(double a, double b) {
    return std::abs(a - b) < 1e-6;
}

/// Layout invariants: real nodes do not overlap, edges start and end on
/// their nodes' borders, everything is inside the drawing area.
void checkLayout(const Schematic& s) {
    std::vector<const Node*> real;
    for (const auto& n : s.nodes)
        if (n.kind != NodeKind::Dummy)
            real.push_back(&n);
    for (std::size_t i = 0; i < real.size(); ++i) {
        const Node& a = *real[i];
        CHECK(a.w > 0);
        CHECK(a.h > 0);
        CHECK(a.x >= 0);
        CHECK(a.y >= 0);
        CHECK(a.x + a.w <= s.width + 1e-6);
        CHECK(a.y + a.h <= s.height + 1e-6);
        for (std::size_t j = i + 1; j < real.size(); ++j) {
            const Node& b = *real[j];
            const bool apart = a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y;
            INFO(a.name << " / " << b.name);
            CHECK(apart);
        }
    }
    for (const auto& e : s.edges) {
        REQUIRE(e.points.size() >= 2);
        const Node& f = s.nodes[e.from];
        const Node& t = s.nodes[e.to];
        const auto& p0 = e.points.front();
        const auto& p1 = e.points.back();
        // Forward edges leave on the right and enter on the left; reversed
        // (cycle) edges the other way round.
        const bool forward = near(p0.x, f.x + f.w) && near(p1.x, t.x);
        const bool backward = near(p0.x, f.x) && near(p1.x, t.x + t.w);
        CHECK((forward || backward));
        CHECK((p0.y > f.y && p0.y < f.y + f.h));
        CHECK((p1.y > t.y && p1.y < t.y + t.h));
        for (std::size_t i = 1; i < e.points.size(); ++i) {
            const auto& a = e.points[i - 1];
            const auto& b = e.points[i];
            for (const auto* n : real) {
                if (n->id == e.from || n->id == e.to)
                    continue;
                // Curves remain inside the rectangle between their endpoints.
                const bool separated = std::max(a.x, b.x) <= n->x || n->x + n->w <= std::min(a.x, b.x) ||
                                       std::max(a.y, b.y) <= n->y || n->y + n->h <= std::min(a.y, b.y);
                INFO(f.name << " -> " << t.name << " crosses " << n->name);
                CHECK(separated);
            }
        }
    }
}

const Node& nodeNamed(const Schematic& s, std::string_view name) {
    const Node* n = s.find(name);
    if (!n) {
        for (const auto& m : s.nodes)
            UNSCOPED_INFO("node " << m.name);
        FAIL("no node " << name);
    }
    return *n;
}

bool hasEdge(const Schematic& s, std::string_view from, std::string_view to, EdgeKind kind) {
    const Node* f = s.find(from);
    const Node* t = s.find(to);
    return f && t && std::ranges::any_of(s.edges, [&](const Edge& e) {
               return e.from == f->id && e.to == t->id && e.kind == kind;
           });
}

} // namespace

TEST_CASE("Schematic of a two-flop synchronizer", "[schematic]") {
    auto r = analyze("module top(input clk_a, input clk_b, input d, output y);\n"
                     "  reg a, s1, s2;\n"
                     "  always @(posedge clk_a) a <= d;\n"
                     "  always @(posedge clk_b) begin s1 <= a; s2 <= s1; end\n"
                     "  assign y = s2;\n"
                     "endmodule\n");
    auto s = buildForPath(*r.cdc, r.path("top.a", "top.s1").id);
    REQUIRE(s.nodes.size() == 4);
    CHECK(nodeNamed(s, "output:top.y").kind == NodeKind::Output);
    CHECK(nodeNamed(s, "output:top.y").observedStages == 2);
    CHECK(hasEdge(s, "top.s2", "output:top.y", EdgeKind::Output));
    CHECK(nodeNamed(s, "top.a").roles == kSource);
    CHECK(nodeNamed(s, "top.a").clock == "clk_a");
    CHECK(nodeNamed(s, "top.s1").roles == kDestination);
    CHECK(nodeNamed(s, "top.s2").roles == kSyncStage);
    CHECK(nodeNamed(s, "top.s2").clock == "clk_b");
    REQUIRE(hasEdge(s, "top.a", "top.s1", EdgeKind::Path));
    CHECK(hasEdge(s, "top.s1", "top.s2", EdgeKind::Chain));
    const auto& crossing = *std::ranges::find_if(s.edges, [](const Edge& e) { return e.kind == EdgeKind::Path; });
    CHECK(crossing.crossesClocks);
    CHECK(s.title.find("clk_a") != std::string::npos);
    CHECK(nodeNamed(s, "top.s1").detail.find("clock: clk_b") != std::string::npos);

    layout(s);
    checkLayout(s);
    CHECK(nodeNamed(s, "top.a").layer == 0);
    CHECK(nodeNamed(s, "top.s1").layer == 1);
    CHECK(nodeNamed(s, "top.s2").layer == 2);
    CHECK(nodeNamed(s, "top.a").x < nodeNamed(s, "top.s1").x);
    CHECK(countCrossings(s) == 0);
    // A single edge per side uses the middle of the box.
    const auto& e0 = s.edges.front();
    CHECK(near(e0.points.front().y, nodeNamed(s, "top.a").y + nodeNamed(s, "top.a").h / 2));
}

TEST_CASE("Schematic merges every source of a destination's logic", "[schematic]") {
    auto r = analyze("module top(input clk_a, input clk_b, input clk_c, input x, input z, output y);\n"
                     "  reg a, c, s1, s2;\n"
                     "  always @(posedge clk_a) a <= x;\n"
                     "  always @(posedge clk_c) c <= z;\n"
                     "  always @(posedge clk_b) begin s1 <= a | c; s2 <= s1; end\n"
                     "  assign y = s2;\n"
                     "endmodule\n",
                     "set_clock_groups -asynchronous -group clk_a -group clk_b -group clk_c\n");
    auto s = buildForPath(*r.cdc, r.path("top.a", "top.s1").id);
    CHECK(s.paths.size() == 2); // a -> s1 and c -> s1
    std::size_t logic = 0;
    for (const auto& n : s.nodes)
        logic += n.kind == NodeKind::Logic ? 1U : 0U;
    REQUIRE(logic == 1);
    const auto& gate = *std::ranges::find(s.nodes, NodeKind::Logic, &Node::kind);
    CHECK(gate.label == "or");
    CHECK(std::ranges::count(s.edges, gate.id, &Edge::to) == 2);
    // The two inputs of the gate enter at different ports.
    CHECK(nodeNamed(s, "top.c").clock == "clk_c");
    layout(s);
    checkLayout(s);
    {
        std::vector<double> ports;
        for (const auto& e : s.edges)
            if (e.to == gate.id)
                ports.push_back(e.points.back().y);
        REQUIRE(ports.size() == 2);
        CHECK_FALSE(near(ports[0], ports[1]));
    }
    CHECK(nodeNamed(s, "top.a").layer == nodeNamed(s, "top.c").layer);
    CHECK(gate.layer < nodeNamed(s, "top.s1").layer);

    // Even if the structure itself fills the limit, the other source on
    // the same pin must be accounted for in the truncation flag.
    auto grouped = *r.cdc;
    const auto focus = r.path("top.a", "top.s1").id;
    const auto sibling = r.path("top.c", "top.s1").id;
    grouped.paths[focus].structure = grouped.structures.size();
    grouped.structures.emplace_back();
    grouped.structures.back().paths = {focus};
    const SchematicFactory factory(grouped);
    for (const auto limit : {0U, 1U, 2U, 3U}) {
        CAPTURE(limit);
        auto limited = factory.build(focus, BuildOptions{limit});
        auto expected = std::vector{focus, sibling};
        expected.resize(std::min(expected.size(), static_cast<std::size_t>(limit)));
        CHECK(limited.paths == expected);
        CHECK(limited.truncated == (limit < 2));
    }
}

TEST_CASE("Schematic of a qualified data path shows the qualifier", "[schematic]") {
    auto r = analyze("module top(input clk_a, input clk_b, input [7:0] d, input v, output reg [7:0] q);\n"
                     "  reg [7:0] data; reg valid, s1, s2;\n"
                     "  always @(posedge clk_a) begin data <= d; valid <= v; end\n"
                     "  always @(posedge clk_b) begin s1 <= valid; s2 <= s1; if (s2) q <= data; end\n"
                     "endmodule\n");
    const auto& path = r.path("top.data", "top.q");
    REQUIRE(path.status == AnalysisStatus::Safe);
    REQUIRE(path.hasUnverifiedProtocol());
    CHECK(path.reviewStatus() == AnalysisStatus::NeedsReview);
    auto s = buildForPath(*r.cdc, path.id);
    CHECK((nodeNamed(s, "top.s2").roles & kQualifier) != 0);
    CHECK(hasEdge(s, "top.s2", "top.q", EdgeKind::Qualifier));
    CHECK(nodeNamed(s, "top.q").status == AnalysisStatus::NeedsReview);
    layout(s);
    checkLayout(s);
    const auto svg = toSvg(s, *r.cdc);
    CHECK(svg.find("Needs review</tspan>") != std::string::npos);
    CHECK(svg.find("Safe</tspan>") == std::string::npos);
    CHECK(path.status == AnalysisStatus::Safe);
}

TEST_CASE("Qualifier control evidence preserves retimed physical bits", "[schematic][qualifier-control]") {
    for (const bool packed : {false, true}) {
        for (const int depth : {0, 1, 2}) {
            for (const auto style : {"hold", "zero", "mask"}) {
                CAPTURE(packed, depth, style);
                const auto state = [&](int i) {
                    return packed ? "delay[" + std::to_string(i) + "]" : "delay" + std::to_string(i);
                };
                std::string rtl = "module top(input clk_a,clk_b,v,input [7:0] d,output reg [7:0] q,output reg monitor);\n"
                                  "reg [7:0] data;reg valid,s1,s2;\n";
                // Keep a two-bit physical vector even in the one-delay case.
                if (packed && depth)
                    rtl += "reg [1:0] delay;\n";
                else
                    for (int i = 0; i < depth; ++i)
                        rtl += "reg " + state(i) + ";\n";
                rtl += "always @(posedge clk_a)begin data<=d;valid<=v;end\n"
                       "always @(posedge clk_b)begin s1<=valid;s2<=s1;monitor<=s2;\n";
                for (int i = 0; i < depth; ++i)
                    rtl += state(i) + "<=" + (i == 0 ? "s2" : state(i-1)) + ";\n";
                const auto control = depth ? state(depth-1) : std::string("s2");
                if (std::string_view(style) == "mask")
                    rtl += "q<=data & {8{" + control + "}};\n";
                else
                    rtl += "if(" + control + ")q<=data;" + (std::string_view(style) == "zero" ? "else q<=0;" : "");
                rtl += "end endmodule";
                auto result = analyze(rtl);
                const auto& path = result.path("top.data", "top.q");
                REQUIRE(path.syncType == SyncType::QualifiedData);
                REQUIRE(path.reviewStatus() == AnalysisStatus::NeedsReview);
                const auto* trace = result.cdc->qualifierControlFor(path);
                REQUIRE(trace);
                REQUIRE(trace->complete);
                CHECK(trace->root.name == "top.s2");
                auto drawing = buildForPath(*result.cdc, path.id);
                CHECK(nodeNamed(drawing, "top.s2").clock == path.dstClockName);
                std::string previous = "top.s2";
                for (int i = 0; i < depth; ++i) {
                    const auto name = "top." + state(i);
                    const auto& controlNode = nodeNamed(drawing, name);
                    CHECK((controlNode.roles & kQualifierState) != 0);
                    CHECK((controlNode.roles & kSyncStage) == 0);
                    CHECK(controlNode.loc.valid());
                    CHECK(endpointLabel(controlNode, &path) == "Control FF");
                    CHECK(hasEdge(drawing, previous, name, EdgeKind::Qualifier));
                    previous = name;
                }
                CHECK(hasEdge(drawing, previous, "top.q", EdgeKind::Qualifier));
                if (depth)
                    CHECK_FALSE(hasEdge(drawing, "top.s2", "top.q", EdgeKind::Qualifier));
                layout(drawing);
                checkLayout(drawing);
                const auto svg = toSvg(drawing, *result.cdc);
                CHECK(svg.find("protocol timing not verified") != std::string::npos);
                CHECK(svg.find("Needs review</tspan>") != std::string::npos);
                CHECK(svg.find("Safe</tspan>") == std::string::npos);
                if (depth)
                    CHECK(svg.find("Control FF</text>") != std::string::npos);
            }
        }
    }
}

TEST_CASE("Qualifier trace uses the actual late packed taps", "[schematic][qualifier-control]") {
    for (const bool compare : {false, true}) {
        const auto control = compare ? "(s[3:2] == 2'b11)" : "s[3]";
        auto result = analyze(std::string("module top(input clk_a,clk_b,v,input [7:0] d,output reg [7:0] q);"
                              "reg [7:0] data;reg valid;reg [3:0] s;"
                              "always @(posedge clk_a)begin data<=d;valid<=v;end "
                              "always @(posedge clk_b)begin s<={s[2:0],valid};if(") + control + ")q<=data;end endmodule");
        const auto& path = result.path("top.data", "top.q");
        REQUIRE(path.syncType == SyncType::QualifiedData);
        const auto* trace = result.cdc->qualifierControlFor(path);
        REQUIRE(trace);
        REQUIRE(trace->complete);
        auto drawing = buildForPath(*result.cdc, path.id);
        CHECK(hasEdge(drawing, "top.s[3]", "top.q", EdgeKind::Qualifier));
        CHECK(bool(drawing.find("top.s[2]")) == compare);
        CHECK_FALSE(drawing.find("top.s[1]"));
        CHECK_FALSE(drawing.find("top.s[0]"));
        CHECK(trace->roots.size() == 1);
        CHECK(trace->root.name == (compare ? "top.s[2]" : "top.s[3]"));
        if (compare) {
            // Reading s[2] cuts the recognized chain there. Its successor
            // remains a real control state and must not be promoted to a tap.
            CHECK((nodeNamed(drawing, "top.s[3]").roles & kQualifierState) != 0);
            CHECK(hasEdge(drawing, "top.s[2]", "top.s[3]", EdgeKind::Qualifier));
        }
        layout(drawing);
        checkLayout(drawing);
    }
}

TEST_CASE("Bounded qualifier presentation tracing is visibly incomplete", "[schematic][qualifier-control]") {
    auto result = analyze("module top(input clk_a,clk_b,v,input [191:0] d,output reg [191:0] q,output reg monitor);"
                          "reg [191:0] data;reg valid,s1,s2;"
                          "always @(posedge clk_a)begin data<=d;valid<=v;end "
                          "always @(posedge clk_b)begin s1<=valid;s2<=s1;monitor<=s2;q<=data & {192{s2}};end endmodule");
    const auto& path = result.path("top.data", "top.q");
    REQUIRE(path.syncType == SyncType::QualifiedData);
    const auto* trace = result.cdc->qualifierControlFor(path);
    REQUIRE(trace);
    CHECK_FALSE(trace->complete);
    CHECK(trace->dependencies.size() <= 128);
    auto drawing = buildForPath(*result.cdc, path.id);
    CHECK(drawing.title.find("control trace incomplete") != std::string::npos);
    layout(drawing);
    checkLayout(drawing);
    CHECK(toSvg(drawing, *result.cdc).find("control trace incomplete") != std::string::npos);
    CHECK(path.reviewStatus() == AnalysisStatus::NeedsReview);
}

TEST_CASE("Schematic names the earliest observed output and its actual stage", "[schematic][output-observation]") {
    CdcOptions options;
    options.minSyncStages = 1;
    for (const bool early : {true, false}) {
        CAPTURE(early);
        const auto output = early ? "m" : "s";
        const auto rtl = std::string("module top(input clk_a,clk_b,d,output q,stable); reg a,m,s; ") +
            "always @(posedge clk_a)a<=d; always @(posedge clk_b)begin m<=a;s<=m;end assign q=" + output + "; assign stable=" + (early ? "s" : "1'b0") + "; endmodule";
        auto r = analyze(rtl, kAsync, options);
        const auto& path = r.path("top.a", "top.m");
        REQUIRE(path.syncStages == 2);
        const auto* observed = r.cdc->observedOutputFor(path);
        REQUIRE(observed);
        CHECK(observed->name == "top.q");
        REQUIRE(observed->stages.size() == (early ? 1 : 2));
        CHECK(observed->stages.back().name == (early ? "top.m" : "top.s"));
        CHECK(observed->loc.line > 0);
        auto drawing = buildForPath(*r.cdc, path.id);
        const auto& port = nodeNamed(drawing, "output:top.q");
        CHECK(port.kind == NodeKind::Output);
        CHECK(port.clock.empty());
        CHECK(port.loc.file == observed->loc.file);
        CHECK(port.loc.line == observed->loc.line);
        CHECK(port.status == path.reviewStatus());
        CHECK(hasEdge(drawing, early ? "top.m" : "top.s", port.name, EdgeKind::Output));
        layout(drawing);
        checkLayout(drawing);
        const auto svg = toSvg(drawing, *r.cdc);
        CHECK(svg.find("Earliest output q") != std::string::npos);
        CHECK(svg.find(early ? "after 1 stage" : "after 2 stages") != std::string::npos);
    }
}

TEST_CASE("One synchronizer bit exposes all directly and indirectly observed outputs", "[schematic][output-observation]") {
    for (bool reset : {false, true}) {
        CAPTURE(reset);
        const std::string rtl = reset
            ? "module top(input clk_b,rst_n,output direct, inverted, mixed, stable); reg m,s;"
              "always @(posedge clk_b or negedge rst_n) if(!rst_n) begin m<=0;s<=0;end else begin m<=1;s<=m;end "
            : "module top(input clk_a,clk_b,d,output direct, inverted, mixed, stable); reg a,m,s;"
              "always @(posedge clk_a)a<=d;always @(posedge clk_b)begin m<=a;s<=m;end ";
        auto r = analyze(rtl + "assign direct=m;assign inverted=~m;assign mixed=m^s;assign stable=s;endmodule",
                         reset ? "create_clock -name B -period 13 [get_ports clk_b]\n" : kAsync);
        REQUIRE(r.cdc->paths.size() == 1);
        const auto& path = r.cdc->paths.front();
        CHECK(hasHit(path, reset ? "CDC-006" : "CDC-002"));
        const auto* output = r.cdc->observedOutputFor(path);
        REQUIRE(output);
        CHECK(output->otherOutputs.size() == 2);
        CHECK_FALSE(output->outputsOmitted);
        auto drawing = buildForPath(*r.cdc, path.id);
        for (const auto* name : {"output:top.direct", "output:top.inverted", "output:top.mixed"}) {
            const auto& port = nodeNamed(drawing, name);
            CHECK(port.observedStages == 1);
            CHECK(port.loc.valid());
            CHECK(hasEdge(drawing, "top.m", name, EdgeKind::Output));
        }
        CHECK_FALSE(drawing.find("output:top.stable"));
        CHECK(endpointLabel(nodeNamed(drawing, "output:top.direct"), &path) == "Direct output");
        CHECK(endpointLabel(nodeNamed(drawing, "output:top.inverted"), &path) == "Inverted output");
        CHECK(endpointLabel(nodeNamed(drawing, "output:top.mixed"), &path) == "Output via logic");
        layout(drawing);
        checkLayout(drawing);
        const auto svg = toSvg(drawing, *r.cdc);
        CHECK(svg.find("3 output bits shown after 1 stage") != std::string::npos);
        CHECK(svg.find(">Direct output</text>") != std::string::npos);
        CHECK(svg.find(">Inverted output</text>") != std::string::npos);
        CHECK(svg.find(">Output via logic</text>") != std::string::npos);
    }
}

TEST_CASE("Output polarity follows aliases without hiding intervening logic", "[schematic][output-observation]") {
    auto r = analyze("module top(input clk_a,clk_b,d,output y0,y1,y2,y3,stable);reg a,m,s;"
                     "always @(posedge clk_a)a<=d;always @(posedge clk_b)begin m<=a;s<=m;end "
                     "wire pass=m;wire inv=~pass;wire mix=m^s;"
                     "assign y0=inv;assign y1=~inv;assign y2=~mix;assign y3=m?s:~s;assign stable=s;endmodule", kAsync);
    const auto& path = r.path("top.a", "top.m");
    const auto drawing = buildForPath(*r.cdc, path.id);
    CHECK(nodeNamed(drawing, "output:top.y0").outputConnection == OutputConnection::Inverted);
    CHECK(nodeNamed(drawing, "output:top.y1").outputConnection == OutputConnection::Direct);
    CHECK(nodeNamed(drawing, "output:top.y2").outputConnection == OutputConnection::Logic);
    CHECK(nodeNamed(drawing, "output:top.y3").outputConnection == OutputConnection::Logic);
}

TEST_CASE("Wide observed output fanout has a visible example limit", "[schematic][output-observation]") {
    auto r = analyze("module top(input clk_a,clk_b,d,output [15:0] taps,output stable);reg a,m,s;"
                     "always @(posedge clk_a)a<=d;always @(posedge clk_b)begin m<=a;s<=m;end "
                     "assign taps={16{m}};assign stable=s;endmodule", kAsync);
    const auto& path = r.path("top.a", "top.m");
    const auto* output = r.cdc->observedOutputFor(path);
    REQUIRE(output);
    CHECK(output->otherOutputs.size() == 7);
    CHECK(output->outputsOmitted);
    REQUIRE(output->additionalOutputs);
    REQUIRE(output->additionalOutputs->size() == 8);
    CHECK(output->additionalOutputs->front().name == "top.taps[7]");
    CHECK(output->additionalOutputs->back().name == "top.taps[0]");
    CHECK(output->additionalOutputs->back().connection == OutputConnection::Direct);
    auto drawing = buildForPath(*r.cdc, path.id);
    CHECK_FALSE(drawing.find("output:top.taps[0]"));
    layout(drawing);
    checkLayout(drawing);
    CHECK(toSvg(drawing, *r.cdc).find("more outputs omitted") != std::string::npos);
}

TEST_CASE("Observed output preserves reset bit identity and stronger findings", "[schematic][output-observation]") {
    for (const unsigned bit : {0U, 1U}) {
        for (const bool early : {true, false}) {
            CAPTURE(bit, early);
            CdcOptions options;
            options.minSyncStages = 1;
            const auto rtl = std::string("module top(input clk_b,rst_n,output early,stable); reg [1:0] m,s;\n") +
                "always @(posedge clk_b or negedge rst_n)if(!rst_n)begin m<=0;s<=0;end else begin m<=3;s<=m;end\n" +
                "assign early=" + (early ? "m" : "s") + "[" + std::to_string(bit) + "];assign stable=" + (early ? "&s" : "1'b0") + ";endmodule";
            auto r = analyze(rtl, "create_clock -name B -period 13 [get_ports clk_b]\n", options);
            const auto found = std::ranges::find_if(r.cdc->paths, [](const auto& p) {return p.syncType == SyncType::ResetSync;});
            REQUIRE(found != r.cdc->paths.end());
            const auto* observed = r.cdc->observedOutputFor(*found);
            REQUIRE(observed);
            CHECK(observed->name == "top.early");
            REQUIRE(observed->stages.size() == (early ? 1 : 2));
            CHECK(observed->stages.front().name == "top.m[" + std::to_string(bit) + "]");
            CHECK(observed->stages.back().name == std::string(early ? "top.m[" : "top.s[") + std::to_string(bit) + "]");
            auto drawing = buildForPath(*r.cdc, found->id);
            CHECK(nodeNamed(drawing, "output:top.early").clock.empty());
            layout(drawing);
            checkLayout(drawing);
        }
    }
    auto r = analyze("module top(input clk_a,clk_b,d,output reg q,stable); reg a;\n"
                     "always @(posedge clk_a)a<=d;always @(posedge clk_b)begin q<=a;stable<=q;end endmodule", kAsync);
    const auto& path = r.path("top.a", "top.q");
    auto drawing = buildForPath(*r.cdc, path.id);
    CHECK(nodeNamed(drawing, "top.q").kind == NodeKind::Register);
    CHECK(nodeNamed(drawing, "output:top.q").kind == NodeKind::Output);
    CHECK(nodeNamed(drawing, "output:top.q").status == path.reviewStatus());
    CHECK(path.reviewStatus() != AnalysisStatus::Safe);
    CHECK(hasEdge(drawing, "top.q", "output:top.q", EdgeKind::Output));
}

TEST_CASE("Reset schematic draws its actual internal reader rather than only the later output", "[schematic][reset-reader]") {
    auto result = analyze("module top(input clk_b,rst_n,d,output stable,output reg q);\n"
        "reg s1,s2,s3;always @(posedge clk_b or negedge rst_n)if(!rst_n)begin s1<=0;s2<=0;s3<=0;end "
        "else begin s1<=1;s2<=s1;s3<=s2;end assign stable=s3;\n"
        "always @(posedge clk_b or negedge s2)if(!s2)q<=0;else q<=d;endmodule",
        "create_clock -name B -period 13 [get_ports clk_b]\nset_input_delay -clock B 0 [get_ports d]\n");
    const auto& path = result.path("top.rst_n", "top.s1");
    REQUIRE(path.status == AnalysisStatus::Safe);
    REQUIRE(path.syncStages == 3);
    auto drawing = buildForPath(*result.cdc, path.id);
    const auto& reader = nodeNamed(drawing, "reader:" + std::to_string(path.id) + ":0");
    CHECK(reader.clock == "B");
    CHECK(reader.detail.find("top.q") != std::string::npos);
    CHECK(reader.detail.find("top.s2") != std::string::npos);
    CHECK(reader.loc.line == 3);
    CHECK(std::ranges::any_of(drawing.edges, [&](const auto& edge) {
        return edge.from == nodeNamed(drawing, "top.s2").id && edge.to == reader.id && edge.label.find("ARST") != std::string::npos;
    }));
    layout(drawing);
    checkLayout(drawing);
    const auto svg = toSvg(drawing, *result.cdc);
    CHECK(svg.find("Internal reader examples") != std::string::npos);
}

TEST_CASE("Equivalent reset controls reuse stages while preserving other reader branches", "[schematic][reset-reader]") {
    for (const std::string kind : {"equivalent", "partial", "foreign", "early"}) {
        CAPTURE(kind);
        const auto guard = kind == "partial" ? "s1[0]" : "&s1";
        std::string rtl = "module top(input clk,clk_c,rst_n,output [2:0] y,output early,output reg q);"
            "reg [2:0] s1,s2;wire control=" + std::string(guard) + ";"
            "always @(posedge clk or negedge rst_n)if(!rst_n)s1<=0;else s1<=3'b111;"
            "always @(posedge clk or negedge rst_n)if(!rst_n)s2<=0;else if(control)s2<=3'b111;else s2<=s1;"
            "assign y=s2;assign early=" + std::string(kind == "early" ? "s1[0]" : "1'b0") + ";";
        if (kind == "foreign")
            rtl += "always @(posedge clk_c)q<=s1[0];";
        else
            rtl += "always @(posedge clk)q<=0;";
        rtl += "endmodule";
        const auto result = analyze(rtl, "create_clock -name B -period 13 [get_ports clk]\n"
            "create_clock -name C -period 17 [get_ports clk_c]\nset_clock_groups -asynchronous -group B -group C\n");
        const auto& path = result.path("top.rst_n", "top.s1");
        CHECK((path.status == AnalysisStatus::Safe) == (kind == "equivalent"));
        const auto* readers = result.cdc->internalReadersFor(path);
        REQUIRE(readers);
        const bool equivalent = kind != "partial";
        CHECK(std::ranges::count(readers->examples, true, &InternalResetReader::equivalentDataSample) == (equivalent ? 1 : 0));
        auto drawing = buildForPath(*result.cdc, path.id);
        const auto& stage = nodeNamed(drawing, "top.s2");
        CHECK(bool(stage.roles & kEquivalentControl) == equivalent);
        CHECK(std::ranges::count(drawing.nodes, NodeKind::Reader, &Node::kind) ==
              (kind == "partial" || kind == "foreign" ? 1 : 0));
        if (equivalent) {
            CHECK(endpointLabel(stage, &path) == "Same data");
            const auto evidence = std::ranges::find(readers->examples, true, &InternalResetReader::equivalentDataSample);
            REQUIRE(evidence != readers->examples.end());
            CHECK(stage.loc == result.cdc->nodes[evidence->node].loc);
            CHECK(hasEdge(drawing, "top.s1", "top.s2", EdgeKind::Chain));
            CHECK(hasEdge(drawing, "top.s1", "top.s2", EdgeKind::Reader));
            CHECK(stage.detail.find("no additional register or sampling stage") != std::string::npos);
        }
        const auto stageId = stage.id;
        layout(drawing);
        checkLayout(drawing);
        if (equivalent) {
            const auto chain = std::ranges::find_if(drawing.edges, [&](const auto& e) {
                return e.to == stageId && e.kind == EdgeKind::Chain;
            });
            const auto control = std::ranges::find_if(drawing.edges, [&](const auto& e) {
                return e.to == stageId && e.kind == EdgeKind::Reader;
            });
            REQUIRE(chain != drawing.edges.end());
            REQUIRE(control != drawing.edges.end());
            CHECK(chain->points.front().y != control->points.front().y);
            CHECK(chain->points.back().y != control->points.back().y);
            CHECK(control->label == "SRST = D");
            CHECK(control->detail.find("s1[") != std::string::npos);
            CHECK(control->equivalentDataSample);
        }
        const auto svg = toSvg(drawing, *result.cdc);
        CHECK((svg.find("Same data</text>") != std::string::npos) == equivalent);
        CHECK((svg.find("no additional sampling stage") != std::string::npos) == equivalent);
        if (equivalent) {
            auto untyped = *result.cdc;
            for (auto& reader : untyped.internalResetReaders[path.id].examples)
                reader.equivalentDataSample = false;
            const auto plain = buildForPath(untyped, path.id);
            CHECK((nodeNamed(plain, "top.s2").roles & kEquivalentControl) == 0);
            CHECK(equivalentControlSummary(untyped.internalResetReaders[path.id]).empty());
        }
    }
}

TEST_CASE("Internal reader drawings bound examples and preserve unresolved clocks", "[schematic][reset-reader]") {
    std::string rtl = "module top(input clk_b,rst_n,d,output stable";
    for (unsigned n = 0; n < 20; ++n)
        rtl += ",output reg q" + std::to_string(n);
    rtl += ");reg s1,s2,s3;always @(posedge clk_b or negedge rst_n)if(!rst_n)begin s1<=0;s2<=0;s3<=0;end "
           "else begin s1<=1;s2<=s1;s3<=s2;end assign stable=s3;";
    for (unsigned n = 0; n < 20; ++n) {
        const auto name = "q" + std::to_string(n);
        rtl += "always @(posedge clk_b or negedge s2)if(!s2)" + name + "<=0;else " + name + "<=d;";
    }
    rtl += "endmodule";
    auto result = analyze(rtl, "create_clock -name B -period 13 [get_ports clk_b]\nset_input_delay -clock B 0 [get_ports d]\n");
    const auto& path = result.path("top.rst_n", "top.s1");
    const auto* readers = result.cdc->internalReadersFor(path);
    REQUIRE(readers);
    REQUIRE(readers->examples.size() == 16);
    CHECK(readers->omitted);
    auto drawing = buildForPath(*result.cdc, path.id);
    CHECK(std::ranges::count(drawing.nodes, NodeKind::Reader, &Node::kind) == 16);
    layout(drawing);
    checkLayout(drawing);
    CHECK(toSvg(drawing, *result.cdc).find("additional readers not shown") != std::string::npos);
    CHECK(buildForPath(*result.cdc, path.id, BuildOptions{0}).nodes.empty());
    auto unresolved = *result.cdc;
    unresolved.internalResetReaders[path.id].examples.front().clock.clear();
    auto unknownDrawing = buildForPath(unresolved, path.id);
    const auto& first = nodeNamed(unknownDrawing, "reader:" + std::to_string(path.id) + ":0");
    CHECK(first.clock.empty());
    layout(unknownDrawing);
    CHECK(toSvg(unknownDrawing, unresolved).find("clock unresolved") != std::string::npos);
    auto siblings = analyze("module leaf(input clk,r,d,output reg q);always @(posedge clk or negedge r)if(!r)q<=0;else q<=d;endmodule "
        "module top(input clk_b,rst_n,d,output stable,x,y);reg s1,s2,s3;"
        "always @(posedge clk_b or negedge rst_n)if(!rst_n)begin s1<=0;s2<=0;s3<=0;end else begin s1<=1;s2<=s1;s3<=s2;end "
        "assign stable=s3;leaf left(clk_b,s2,d,x);leaf right(clk_b,s2,d,y);endmodule",
        "create_clock -name B -period 13 [get_ports clk_b]\nset_input_delay -clock B 0 [get_ports d]\n");
    auto siblingDrawing = buildForPath(*siblings.cdc, siblings.path("top.rst_n", "top.s1").id);
    std::vector<std::string> labels;
    for (const auto& n : siblingDrawing.nodes)
        if (n.kind == NodeKind::Reader) {
            labels.push_back(n.label);
            CHECK(n.label.find("reader:") == std::string::npos);
            CHECK(n.label.find("top.") != std::string::npos);
        }
    REQUIRE(labels.size() == 2);
    CHECK(labels[0] != labels[1]);
    auto muxClock = analyze("module top(input clk_b,clk_c,rst_n,d,sel,output stable,output reg q);"
        "wire chosen=sel?clk_b:clk_c;reg s1,s2,s3;"
        "always @(posedge clk_b or negedge rst_n)if(!rst_n)begin s1<=0;s2<=0;s3<=0;end else begin s1<=1;s2<=s1;s3<=s2;end "
        "assign stable=s3;always @(posedge chosen or negedge s2)if(!s2)q<=0;else q<=d;endmodule",
        "create_clock -name B -period 13 [get_ports clk_b]\ncreate_clock -name C -period 17 [get_ports clk_c]\n"
        "set_clock_groups -asynchronous -group B -group C\nset_input_delay -clock B 0 [get_ports d]\n");
    const auto& partialPath = muxClock.path("top.rst_n", "top.s1");
    const auto* partialReaders = muxClock.cdc->internalReadersFor(partialPath);
    REQUIRE(partialReaders);
    REQUIRE(partialReaders->examples.size() == 1);
    CHECK(partialReaders->examples.front().clock == "top.chosen");


}

TEST_CASE("Single-stage review presentation separates configured depth from rule status", "[schematic][review]") {
    CdcOptions options;
    options.minSyncStages = 1;
    auto r = analyze(R"(
module top(input clk_a,clk_b,d,e, output reg one,two);
reg a,b,meta;
always @(posedge clk_a) begin a<=d; b<=e; end
always @(posedge clk_b) begin one<=a; meta<=b; two<=meta; end
endmodule
)", kAsync, options);
    const auto& pending = r.path("top.a", "top.one");
    const auto& clean = r.path("top.b", "top.meta");
    REQUIRE(pending.status == AnalysisStatus::Safe);
    CHECK_FALSE(pending.hasUnverifiedProtocol());
    CHECK(pending.reviewStatus() == AnalysisStatus::NeedsReview);
    CHECK(clean.reviewStatus() == AnalysisStatus::Safe);
    auto drawing = buildForPath(*r.cdc, pending.id);
    CHECK(nodeNamed(drawing, "top.one").status == AnalysisStatus::NeedsReview);
    layout(drawing);
    checkLayout(drawing);
    const auto svg = toSvg(drawing, *r.cdc);
    CHECK(svg.find("Needs review</tspan>") != std::string::npos);
    CHECK(svg.find(kSingleStageReviewReason) != std::string::npos);
    auto control = buildForPath(*r.cdc, clean.id);
    layout(control);
    const auto cleanSvg = toSvg(control, *r.cdc);
    CHECK(cleanSvg.find("Safe</tspan>") != std::string::npos);
    CHECK(cleanSvg.find(kSingleStageReviewReason) == std::string::npos);
    auto stronger = pending;
    stronger.waived = true; // waiving an unrelated rule does not prove timing reliability
    CHECK(stronger.reviewStatus() == AnalysisStatus::NeedsReview);
    for (const auto status : {AnalysisStatus::PotentialRisk, AnalysisStatus::Violation}) {
        stronger.status = status;
        CHECK(stronger.reviewStatus() == status);
    }
}

TEST_CASE("Protocol review presentation preserves stronger findings and rule waivers", "[schematic][review]") {
    CdcPath path;
    path.waived = true;
    path.syncStatus = SyncStatus::NecessaryConditionsVerified;
    CHECK(path.reviewStatus() == AnalysisStatus::Safe);
    path.syncStatus = SyncStatus::ProtocolUnverified;
    CHECK(path.reviewStatus() == AnalysisStatus::NeedsReview);
    path.syncStatus = SyncStatus::StructureRecognized;
    path.unverified.push_back("event spacing has not been verified");
    CHECK(path.reviewStatus() == AnalysisStatus::NeedsReview);
    CHECK(path.status == AnalysisStatus::Safe);
    for (const auto status : {AnalysisStatus::NeedsReview, AnalysisStatus::PotentialRisk, AnalysisStatus::Violation}) {
        path.status = status;
        CHECK(path.reviewStatus() == status);
    }
}

TEST_CASE("Schematic of a reconvergence shows the meeting register", "[schematic][CDC-005]") {
    auto r = analyze("module top(input clk_a, input clk_b, input x, input z, output reg y);\n"
                     "  reg a1, a2, sa1, sa2, sb1, sb2;\n"
                     "  always @(posedge clk_a) begin a1 <= x; a2 <= z; end\n"
                     "  always @(posedge clk_b) begin sa1 <= a1; sa2 <= sa1; sb1 <= a2; sb2 <= sb1; y <= sa2 & sb2; "
                     "end\n"
                     "endmodule\n");
    auto s = buildForPath(*r.cdc, r.path("top.a1", "top.sa1").id);
    const Node& y = nodeNamed(s, "top.y");
    CHECK((y.roles & kReconvergence) != 0);
    CHECK(y.status == AnalysisStatus::PotentialRisk);
    CHECK(hasEdge(s, "top.sa2", "top.y", EdgeKind::Reconvergence));
    layout(s);
    checkLayout(s);
}

TEST_CASE("Layout breaks cycles and routes long edges through dummies", "[schematic][layout]") {
    Schematic s;
    for (const char* name : {"a", "b", "c", "d"}) {
        Node n;
        n.id = s.nodes.size();
        n.name = name;
        n.label = name;
        s.nodes.push_back(n);
    }
    auto edge = [&](std::size_t f, std::size_t t) {
        Edge e;
        e.from = f;
        e.to = t;
        s.edges.push_back(e);
    };
    edge(0, 1);
    edge(1, 2);
    edge(2, 0); // cycle
    edge(0, 3);
    edge(2, 3); // long edge from a's layer: a -> d spans layers
    layout(s);
    checkLayout(s);
    CHECK(s.nodes[0].layer < s.nodes[1].layer);
    CHECK(s.nodes[1].layer < s.nodes[2].layer);
    const auto dummies = std::ranges::count(s.nodes, NodeKind::Dummy, &Node::kind);
    CHECK(dummies >= 1);
    // The reversed edge c -> a still starts at c and ends at a.
    const Edge& back = s.edges[2];
    CHECK(near(back.points.front().x, s.nodes[2].x));
    CHECK(near(back.points.back().x, s.nodes[0].x + s.nodes[0].w));
}

TEST_CASE("Schematics of every example path are well formed and deterministic", "[schematic][example]") {
    struct Example {
        const char* dir;
        std::vector<const char*> files;
        const char* top;
        const char* sdc;
    };
    const std::vector<Example> examples = {
        {"cdc_advanced",
         {"rtl/sync_2ff.v", "rtl/sync_vec.v", "rtl/rst_sync.v", "rtl/pulse_sync.v", "rtl/gray_fifo.v",
          "rtl/handshake.v", "rtl/cdc_advanced.v"},
         "cdc_advanced",
         "constraints/cdc_advanced.sdc"},
        {"cdc_rules", {"rtl/cdc_rules.v"}, "cdc_rules", "constraints/cdc_rules.sdc"}};
    for (const auto& ex : examples) {
        const char* dir = ex.dir;
        auto r = analyzeExample(ex.dir, ex.files, ex.top, ex.sdc);
        for (const auto& p : r.cdc->paths) {
            INFO(dir << " path #" << p.id);
            auto s = buildForPath(*r.cdc, p.id);
            REQUIRE_FALSE(s.nodes.empty());
            CHECK(std::ranges::find(s.paths, p.id) != s.paths.end());
            CHECK(s.find(p.srcName));
            CHECK(s.find(p.dstName));
            layout(s);
            checkLayout(s);
            auto again = buildForPath(*r.cdc, p.id);
            layout(again);
            REQUIRE(again.nodes.size() == s.nodes.size());
            for (std::size_t i = 0; i < s.nodes.size(); ++i) {
                CHECK(again.nodes[i].x == s.nodes[i].x);
                CHECK(again.nodes[i].y == s.nodes[i].y);
            }
        }
    }
}

TEST_CASE("Schematic of an asynchronous FIFO draws the whole structure", "[schematic][fifo]") {
    auto r = analyzeExample("cdc_advanced",
                            {"rtl/sync_2ff.v", "rtl/sync_vec.v", "rtl/rst_sync.v", "rtl/pulse_sync.v",
                             "rtl/gray_fifo.v", "rtl/handshake.v", "rtl/cdc_advanced.v"},
                            "cdc_advanced", "constraints/cdc_advanced.sdc");
    const auto& mem = r.path("cdc_advanced.u_fifo.mem", "cdc_advanced.u_fifo.rdata");
    const SchematicFactory factory(*r.cdc);
    auto s = factory.build(mem.id);
    CHECK(s.paths.size() == 3);
    CHECK(s.title.find("async-fifo structure") != std::string::npos);
    CHECK(nodeNamed(s, "cdc_advanced.u_fifo.mem").kind == NodeKind::Memory);
    CHECK(s.find("cdc_advanced.u_fifo.wptr"));
    CHECK(s.find("cdc_advanced.u_fifo.rptr"));
    CHECK(hasEdge(s, "cdc_advanced.u_fifo.u_w2r.s2", "cdc_advanced.u_fifo.rdata", EdgeKind::Qualifier));
    // Equal short names in different instances are told apart.
    CHECK(nodeNamed(s, "cdc_advanced.u_fifo.u_w2r.s1").label == "u_w2r.s1");
    CHECK(nodeNamed(s, "cdc_advanced.u_fifo.u_r2w.s1").label == "u_r2w.s1");
    CHECK(nodeNamed(s, "cdc_advanced.u_fifo.mem").label == "mem");
    const auto& stage = nodeNamed(s, "cdc_advanced.u_fifo.u_w2r.s2");
    const auto stageSource = std::ranges::find(r.cdc->nodes, stage.name, &SourceNode::name);
    REQUIRE(stageSource != r.cdc->nodes.end());
    CHECK_FALSE(stageSource->loc.file.empty());
    CHECK(stage.loc == stageSource->loc);
    const auto next = factory.build(mem.id);
    CHECK(nodeNamed(next, stage.name).loc == stage.loc);
    layout(s);
    checkLayout(s);
}

TEST_CASE("Schematic source lookup keeps first matches and missing locations", "[schematic][locations]") {
    CdcResult cdc;
    const auto addNode = [&](const char* name, std::uint32_t line) {
        auto& node = cdc.nodes.emplace_back();
        node.name = name;
        node.loc = {"fallback.v", line, 1};
    };
    addNode("top.send", 4);
    addNode("top.receive", 7);
    addNode("top.stage", 8);
    addNode("top.stage", 90);
    addNode("top.logic", 6);
    auto& path = cdc.paths.emplace_back();
    path.dstRegister = 1;
    path.srcName = "top.send";
    path.dstName = "top.receive";
    path.syncType = SyncType::TwoFlop;
    path.syncRegisters = {"top.receive", "top.stage[0]"};
    path.steps = {{"top.send", "register", {}}, {"top.logic", "logic:and", {}}, {"top.receive", "register", {}}};
    Reconvergence missing;
    missing.at = "top.missing";
    path.reconvergences.push_back(std::move(missing));

    const SchematicFactory factory(cdc);
    for (int repeat = 0; repeat < 2; ++repeat) {
        const auto drawing = factory.build(0);
        CHECK(nodeNamed(drawing, "top.send").loc == cdc.nodes[0].loc);
        CHECK(nodeNamed(drawing, "top.receive").loc == cdc.nodes[1].loc);
        CHECK(nodeNamed(drawing, "top.stage").loc == cdc.nodes[2].loc);
        CHECK(nodeNamed(drawing, "top.logic").loc == cdc.nodes[4].loc);
        CHECK_FALSE(nodeNamed(drawing, "top.missing").loc.valid());
    }
}

TEST_CASE("SVG output draws every node and edge", "[schematic][svg]") {
    auto r = analyzeExample("cdc_advanced",
                            {"rtl/sync_2ff.v", "rtl/sync_vec.v", "rtl/rst_sync.v", "rtl/pulse_sync.v",
                             "rtl/gray_fifo.v", "rtl/handshake.v", "rtl/cdc_advanced.v"},
                            "cdc_advanced", "constraints/cdc_advanced.sdc");
    auto s = buildForPath(*r.cdc, r.path("cdc_advanced.a_x", "cdc_advanced.u_mix.meta").id);
    layout(s);
    const std::string svg = toSvg(s, *r.cdc);
    auto count = [&](std::string_view needle) {
        std::size_t n = 0;
        for (auto pos = svg.find(needle); pos != std::string::npos; pos = svg.find(needle, pos + 1))
            ++n;
        return n;
    };
    const auto real = static_cast<std::size_t>(
        std::ranges::count_if(s.nodes, [](const Node& n) { return n.kind != NodeKind::Dummy; }));
    CHECK(svg.starts_with("<svg "));
    CHECK(svg.ends_with("</svg>\n"));
    CHECK(count("<g class=\"node\">") == real);
    CHECK(count("class=\"edge\"") == s.edges.size());
    CHECK(count("<g") == count("</g>"));
    CHECK(svg.find(">a_x<") != std::string::npos);
    CHECK(svg.find("#d02020") != std::string::npos); // violation color (CDC-004)
    CHECK(svg.find("Launch clk_a") != std::string::npos);
    CHECK(svg.find("Capture clk_b") != std::string::npos);
    CHECK(svg.find(">Launch</text>") != std::string::npos);
    CHECK(svg.find(">Capture</text>") != std::string::npos);
    CHECK(svg.find(">Violation</tspan>") != std::string::npos);
    CHECK(count("data-focus=\"true\"") > 0);
    CHECK(count("data-focus=\"false\"") > 0);
    CHECK(svg.find("url(#arrow)") == std::string::npos);
    CHECK(svg.find("&lt;") == std::string::npos);    // nothing needed escaping here...
    // ...but names with markup characters are escaped.
    s.nodes.front().label = "a<b&c";
    const std::string escaped = toSvg(s, *r.cdc);
    CHECK(escaped.find("a&lt;b&amp;c") != std::string::npos);
}

TEST_CASE("Reusable SVG palettes preserve clock colors and drawing-local fallbacks", "[schematic][svg]") {
    CdcResult result;
    result.paths.resize(3);
    result.paths[0].srcClockName = "zeta";
    result.paths[0].dstClockName = "alpha (negedge)";
    result.paths[1].srcClockName = "beta";
    result.paths[1].dstClockName = "alpha";
    result.paths[2].srcClockName = "(unclocked)";
    result.paths[2].dstClockName = "zeta (negedge)";
    const SvgRenderer renderer(result);

    const auto diagram = [](std::initializer_list<std::string_view> clocks) {
        Schematic drawing;
        for (const auto clock : clocks) {
            Node node;
            node.id = drawing.nodes.size();
            node.clock = clock;
            node.detail = clock;
            drawing.nodes.push_back(std::move(node));
        }
        layout(drawing);
        return drawing;
    };
    const auto checkColor = [](std::string_view svg, const std::string& clock, const std::string& color) {
        const auto start = svg.find("<g class=\"node\"><title>" + clock + "</title>");
        REQUIRE(start != std::string_view::npos);
        const auto end = svg.find("</g>", start);
        REQUIRE(end != std::string_view::npos);
        CHECK(svg.substr(start, end - start).find("fill=\"" + color + "\"") != std::string_view::npos);
    };
    const auto first = diagram({"local_one", "zeta", "alpha (negedge)", "local_two"});
    const auto second = diagram({"local_two", "beta", "local_one (negedge)"});
    const auto firstSvg = renderer.render(first);
    checkColor(firstSvg, "alpha (negedge)", "#cfe2ff");
    checkColor(firstSvg, "zeta", "#ffe0c0");
    checkColor(firstSvg, "local_one", "#ecd8f5");
    checkColor(firstSvg, "local_two", "#fff3b8");
    const auto secondSvg = renderer.render(second);
    checkColor(secondSvg, "beta", "#d8f0d0");
    checkColor(secondSvg, "local_two", "#ecd8f5");
    checkColor(secondSvg, "local_one (negedge)", "#fff3b8");
    CHECK(renderer.render(first) == firstSvg);
    CHECK(toSvg(second, result) == secondSvg);
}
