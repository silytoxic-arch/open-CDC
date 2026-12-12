// Gowin EDA projects (.gprj, stage 77): the import, the settings of the impl
// directory, the top chosen without a top module, the Gowin cell models and
// the Verilog that Gowin EDA accepts (SystemVerilog in .v files, an input
// port driven by its module).

#include "core/Progress.h"
#include "engine/Acceptance.h"
#include "engine/AnalysisSession.h"
#include "engine/GowinProject.h"
#include "engine/ProjectConfig.h"
#include "frontend/Primitives.h"
#include "frontend/XciModels.h"

#include "../TestUtil.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace opencdc;
using namespace opencdc::engine;

namespace {

bool hasNote(const ProjectConfig& cfg, const std::string& code, const std::string& text = "") {
    return std::ranges::any_of(cfg.importNotes, [&](const Diagnostic& d) {
        if (d.code != code)
            return false;
        if (text.empty() || d.message.find(text) != std::string::npos)
            return true;
        return std::ranges::any_of(d.notes, [&](const std::string& n) { return n.find(text) != std::string::npos; });
    });
}

std::vector<std::string> names(const std::vector<std::filesystem::path>& paths) {
    std::vector<std::string> out;
    for (const auto& p : paths)
        out.push_back(p.filename().string());
    return out;
}

std::string gprj(const std::string& files) {
    return "<?xml version=\"1\" encoding=\"UTF-8\"?>\n<!DOCTYPE gowin-fpga-project>\n<Project>\n"
           "    <Template>FPGA</Template>\n    <Version>5</Version>\n"
           "    <Device name=\"GW2AR-18C\" pn=\"GW2AR-LV18QN88C8/I7\">gw2ar18c-000</Device>\n"
           "    <FileList>\n" +
           files + "    </FileList>\n</Project>\n";
}

std::shared_ptr<const AnalysisResult> run(const ProjectConfig& cfg) {
    AnalysisSession session;
    NullProgressSink progress;
    CancellationToken cancel;
    auto r = session.run(cfg, progress, cancel);
    REQUIRE(r);
    for (const auto& d : r->diagnostics)
        UNSCOPED_INFO(format(d));
    return r;
}

std::size_t count(const AnalysisResult& r, std::string_view code) {
    return static_cast<std::size_t>(
        std::ranges::count_if(r.diagnostics, [&](const Diagnostic& d) { return d.code == code; }));
}

const std::string fifoIpc = R"([General]
module=video_fifo
type=fifo
version=3.0
[Config]
DEPTH_R=9
DEPTH_W=9
SIZE_W=8
STANDARD_FIFO=true
FWFT=false
OUTPUT_REG=false
RDEN_CTRL=false
IMPL=0
RESET=true
RESET_SYNC=true
COUNT_R=false
COUNT_W=false
ECC=false
EN_ALEMPTY=false
EN_ALFULL=false
Read_Write_Check_on_RAM=true
)";

std::string protectedFifo(bool status) {
    const auto names = status ? "Wnum, Rnum, Almost_Empty, " : "";
    const auto declarations = status ? "output [10:0] Wnum; output [10:0] Rnum; output Almost_Empty;\n" : "";
    const auto connections = status ? ".Wnum(Wnum[10:0]), .Rnum(Rnum[10:0]), .Almost_Empty(Almost_Empty),\n" : "";
    return std::string(R"(`pragma protect begin_protected
`pragma protect end_protected
module video_fifo (Data, Reset, WrClk, RdClk, WrEn, RdEn, )") + names + R"(Q, Empty, Full);
input [7:0] Data;
input Reset; input WrClk; input RdClk; input WrEn; input RdEn;
)" + declarations + R"(output [7:0] Q; output Empty; output Full;
wire VCC; wire GND;
\~fifo.video_fifo fifo_inst (
    .Reset(Reset), .RdClk(RdClk), .WrClk(WrClk), .WrEn(WrEn), .RdEn(RdEn),
    .Data(Data[7:0]), .Empty(Empty), .Full(Full),
)" + connections + R"(    .Q(Q[7:0])
);
VCC VCC_cZ (.V(VCC));
GND GND_cZ (.G(GND));
GSR GSR (.GSRI(VCC));
endmodule
)";
}

std::string replaceExpected(std::string source, std::string_view oldText, std::string_view newText) {
    const auto start = source.find(oldText);
    REQUIRE(start != std::string::npos);
    return source.replace(start, oldText.size(), newText);
}

} // namespace

TEST_CASE("Gowin project: files, settings and what is not read", "[engine][gowin]") {
    test::TempDir dir;
    dir.write("src/top.v", "module top; endmodule\n");
    dir.write("src/hdmi.sv", "module hdmi; endmodule\n");
    dir.write("src/pkg.vhd", "package pkg is end package;\n");
    dir.write("src/top.sdc", "");
    dir.write("src/top.cst", "");
    dir.write("src/old.v", "module old; endmodule\n");
    dir.write("src/inc/defs.vh", "`define W 8\n");
    dir.write("p.gprj", gprj("        <File path=\"src/top.v\" type=\"file.verilog\" enable=\"1\"/>\n"
                             "        <File path=\"src/hdmi.sv\" type=\"file.verilog\" enable=\"1\"/>\n"
                             "        <File path=\"src/pkg.vhd\" type=\"file.vhdl\" enable=\"1\"/>\n"
                             "        <File path=\"src/old.v\" type=\"file.verilog\" enable=\"0\"/>\n"
                             "        <File path=\"src/missing.v\" type=\"file.verilog\" enable=\"1\"/>\n"
                             "        <File path=\"src/top.sdc\" type=\"file.sdc\" enable=\"1\"/>\n"
                             "        <File path=\"src/top.cst\" type=\"file.cst\" enable=\"1\"/>\n"
                             "        <File path=\"src/top.gao\" type=\"file.gao\" enable=\"1\"/>\n"));
    dir.write("impl/p_process_config.json", "{\n \"TopModule\" : \"top\",\n \"Verilog_Standard\" : \"Vlg_Std_V2001\",\n"
                                            " \"IncludePath\" : [ \"src/inc\" ],\n \"VHDL_Standard\" : \"VHDL_Std_1993\"\n}\n");
    REQUIRE(isGowinProjectFile(dir.path() / "p.gprj"));
    REQUIRE(isVendorProjectFile(dir.path() / "p.GPRJ"));
    auto r = loadProjectFile(dir.path() / "p.gprj");
    REQUIRE(r);
    const auto& cfg = r.value();
    CHECK(cfg.name == "p");
    CHECK(cfg.top == "top");
    CHECK(names(cfg.sources) == std::vector<std::string>{"top.v", "hdmi.sv", "pkg.vhd", "missing.v"});
    CHECK(names(cfg.constraints) == std::vector<std::string>{"top.sdc"});
    REQUIRE(cfg.includeDirs.size() == 1);
    CHECK(cfg.includeDirs[0].filename() == "inc");
    // a .sv source: SystemVerilog, but the .v files keep the Verilog keywords (Vlg_Std_V2001)
    CHECK(cfg.language == frontend::LanguageStd::SystemVerilog2017);
    CHECK_FALSE(cfg.verilogFilesSystemVerilog);
    CHECK(cfg.options.gowinPrimitives);
    CHECK_FALSE(cfg.options.deepestRootTop); // the top is set
    CHECK(hasNote(cfg, "PRJ-GPRJ-MISSING", "src/missing.v"));
    CHECK(hasNote(cfg, "PRJ-GPRJ-SKIPPED", "src/top.cst (physical constraints)"));
    CHECK(hasNote(cfg, "PRJ-GPRJ-SKIPPED", "src/top.gao (analyzer configuration)"));
    CHECK(hasNote(cfg, "PRJ-GPRJ-SKIPPED", "1 design or constraint file(s) are disabled"));
    CHECK(hasNote(cfg, "PRJ-GPRJ-IMPORT", "device GW2AR-LV18QN88C8/I7"));
    CHECK(hasNote(cfg, "PRJ-GPRJ-IMPORT", "settings impl/p_process_config.json"));

    // the JSON written by 'opencdc import' keeps the Gowin options
    const auto json = projectToJson(cfg, dir.path());
    CHECK(json.find("\"gowinPrimitives\": true") != std::string::npos);
    auto back = parseProjectJson(json, dir.path());
    REQUIRE(back);
    CHECK(back.value().options.gowinPrimitives);
    CHECK(back.value().sources == cfg.sources);
}

TEST_CASE("Gowin project: SystemVerilog 2017 setting, no top module, older settings file", "[engine][gowin]") {
    test::TempDir dir;
    dir.write("src/a.v", "module a; endmodule\n");
    dir.write("nes.gprj", gprj("        <File path=\"src/a.v\" type=\"file.verilog\" enable=\"1\"/>\n"));
    // the older Gowin EDA name of the settings file
    dir.write("impl/project_process_config.json",
              "{\"TopModule\" : \"\", \"Verilog_Standard\" : \"Vlg_Std_Sysv2017\", \"IncludePath\" : []}");
    auto r = projectFromGprjFile(dir.path() / "nes.gprj");
    REQUIRE(r);
    CHECK(r.value().top.empty());
    CHECK(r.value().options.deepestRootTop);
    CHECK(r.value().language == frontend::LanguageStd::SystemVerilog2017);
    CHECK(r.value().verilogFilesSystemVerilog); // Gowin: every Verilog file
    CHECK(hasNote(r.value(), "PRJ-GPRJ-IMPORT", "top not set"));
    const auto json = projectToJson(r.value(), dir.path());
    CHECK(json.find("\"verilogFilesSystemVerilog\": true") != std::string::npos);
    CHECK(json.find("\"topSelection\": \"deepest\"") != std::string::npos);
    auto back = parseProjectJson(json, dir.path());
    REQUIRE(back);
    CHECK(back.value().verilogFilesSystemVerilog);
    CHECK(back.value().options.deepestRootTop);

    // no settings file: Verilog-2001, the deepest root
    std::filesystem::remove(dir.path() / "impl/project_process_config.json");
    auto bare = projectFromGprjFile(dir.path() / "nes.gprj");
    REQUIRE(bare);
    CHECK(bare.value().language == frontend::LanguageStd::Verilog2001);
    CHECK(bare.value().options.deepestRootTop);
    CHECK(hasNote(bare.value(), "PRJ-GPRJ-IMPORT", "no synthesis settings file"));
}

TEST_CASE("Gowin netlist selection replaces enabled siblings in source order", "[engine][gowin]") {
    test::TempDir dir;
    const auto top = dir.write("top.v", "module top; endmodule\n");
    const auto source = dir.write("hdl designs/a.v", "module a; endmodule\n");
    const auto aNetlist = dir.write("hdl designs/a.vo", "module a; endmodule\n");
    const auto bNetlist = dir.write("hdl designs/b.VO", "module b; endmodule\n");
    const auto unrelated = dir.write("other/a.v", "module alias_a; endmodule\n");
    const auto vhdl = dir.write("library_pkg.vhd", "package library_pkg is end package;\n");
    const auto constraints = dir.write("original.sdc", "");
    const auto project = dir.write("p.gprj", gprj(
        "<File path=\"top.v\" type=\"file.verilog\" enable=\"1\"/>\n"
        "<File path=\"hdl designs/a.v\" type=\"file.verilog\" enable=\"1\"/>\n"
        "<File path=\"hdl designs/b.sv\" type=\"file.verilog\" enable=\"1\"/>\n"
        "<File path=\"other/a.v\" type=\"file.verilog\" enable=\"1\"/>\n"
        "<File path=\"library_pkg.vhd\" type=\"file.vhdl\" library=\"aux_lib\" enable=\"1\"/>\n"
        "<File path=\"original.sdc\" type=\"file.sdc\" enable=\"1\"/>\n"));
    dir.write("impl/p_process_config.json", R"({"TopModule":"top","IncludePath":["hdl designs"]})");

    const auto plain = loadProjectFile(project);
    REQUIRE(plain);
    const auto bSource = dir.path() / "hdl designs/b.sv";
    CHECK(plain.value().sources == std::vector{top, source, bSource, unrelated, vhdl});
    CHECK(hasNote(plain.value(), "PRJ-GPRJ-MISSING", "hdl designs/b.sv"));
    CHECK_FALSE(hasNote(plain.value(), "PRJ-GPRJ-NETLIST"));

    const std::vector selected{bNetlist, std::filesystem::path("hdl designs/./a.vo")};
    const auto loaded = loadProjectFile(project, {}, selected);
    REQUIRE(loaded);
    const auto& cfg = loaded.value();
    CHECK(cfg.sources == std::vector{top, aNetlist, bNetlist, unrelated, vhdl});
    CHECK(cfg.sourceLibraries == std::vector<std::string>{"", "", "", "", "aux_lib"});
    CHECK(cfg.constraints == std::vector{constraints});
    CHECK(cfg.includeDirs == std::vector{dir.path() / "hdl designs"});
    CHECK(cfg.top == "top");
    CHECK(cfg.language == frontend::LanguageStd::SystemVerilog2017);
    CHECK(cfg.options.gowinPrimitives);
    CHECK_FALSE(hasNote(cfg, "PRJ-GPRJ-MISSING"));
    CHECK(hasNote(cfg, "PRJ-GPRJ-NETLIST", "hdl designs/a.v"));
    CHECK(hasNote(cfg, "PRJ-GPRJ-NETLIST", "hdl designs/b.sv"));

    const auto saved = dir.path() / "out" / "saved.ocdc.json";
    std::filesystem::create_directory(saved.parent_path());
    REQUIRE_FALSE(saveProjectFile(cfg, saved));
    const auto reloaded = loadProjectFile(saved);
    REQUIRE(reloaded);
    CHECK(reloaded.value().sources == cfg.sources);
    CHECK(reloaded.value().sourceLibraries == cfg.sourceLibraries);
    CHECK(reloaded.value().constraints == cfg.constraints);
    CHECK(reloaded.value().top == cfg.top);
}

TEST_CASE("Gowin netlist selection reports invalid or ambiguous inputs", "[engine][gowin]") {
    test::TempDir dir;
    dir.write("src/a.v", "module a; endmodule\n");
    const auto a = dir.write("src/a.vo", "module a; endmodule\n");
    const auto unrelated = dir.write("other/a.vo", "module a; endmodule\n");
    const auto disabled = dir.write("src/disabled.vo", "module disabled; endmodule\n");
    constexpr const char* enabledSource = "<File path=\"src/a.v\" type=\"file.verilog\" enable=\"1\"/>\n";
    constexpr const char* disabledSource =
        "<File path=\"src/disabled.v\" type=\"file.verilog\" enable=\"0\"/>\n";
    const auto project = dir.write("p.gprj", gprj(std::string(enabledSource) + disabledSource));
    const auto expectError = [&](std::vector<std::filesystem::path> selected, std::string_view reason) {
        const auto result = projectFromGprjFile(project, selected);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == "PRJ-GPRJ-NETLIST");
        CHECK(result.error().message.find(reason) != std::string::npos);
    };
    expectError({unrelated}, "no enabled sibling");
    expectError({disabled}, "no enabled sibling");
    expectError({"src/a.v"}, "expected an existing .vo file");
    expectError({"missing.vo"}, "expected an existing .vo file");
    std::filesystem::create_directory(dir.path() / "folder.vo");
    expectError({"folder.vo"}, "expected an existing .vo file");
    expectError({a, "src/../src/a.vo"}, "more than one selection");

    dir.write("p.gprj", gprj(std::string(enabledSource) +
                            "<File path=\"src/a.sv\" type=\"file.verilog\" enable=\"1\"/>\n"));
    expectError({a}, "more than one enabled source");
    dir.write("p.gprj", gprj(std::string(enabledSource) +
                            "<File path=\"src/a.vo\" type=\"file.verilog\" enable=\"1\"/>\n"));
    expectError({a}, "already enabled");
    const auto plain = loadProjectFile(project);
    REQUIRE(plain);
    CHECK(plain.value().sources.size() == 2);

    const auto invalid = loadProjectFile(dir.path() / "other.ocdc.json", {}, std::vector{a});
    REQUIRE_FALSE(invalid);
    CHECK(invalid.error().code == "PRJ-GPRJ-NETLIST");
}

TEST_CASE("Gowin project negative: malformed projects and settings", "[engine][gowin]") {
    test::TempDir dir;
    dir.write("src/a.v", "module a; endmodule\n");
    // not a Gowin project
    auto notProject = projectFromGprjText("<Other/>", "", dir.path() / "x.gprj");
    REQUIRE_FALSE(notProject);
    CHECK(notProject.error().code == "PRJ-GPRJ-PARSE");
    // no file list
    auto noList = projectFromGprjText("<Project><Version>5</Version></Project>", "", dir.path() / "x.gprj");
    REQUIRE_FALSE(noList);
    CHECK(noList.error().code == "PRJ-GPRJ-PARSE");
    // only missing or disabled design files
    auto none = projectFromGprjText(gprj("<File path=\"src/a.v\" type=\"file.verilog\" enable=\"0\"/>\n"
                                         "<File path=\"src/b.v\" type=\"file.verilog\" enable=\"1\"/>\n"),
                                    "", dir.path() / "x.gprj");
    REQUIRE_FALSE(none);
    CHECK(none.error().code == "PRJ-GPRJ-PARSE");
    // settings that are not JSON: a warning, the files are still imported
    auto badJson = projectFromGprjText(gprj("<File path=\"src/a.v\" type=\"file.verilog\" enable=\"1\"/>\n"),
                                       "{ not json", dir.path() / "x.gprj");
    REQUIRE(badJson);
    CHECK(hasNote(badJson.value(), "PRJ-GPRJ-CONFIG", "could not be read"));
    CHECK(badJson.value().sources.size() == 1);
    // an unknown file can not be opened
    auto missing = projectFromGprjFile(dir.path() / "nope.gprj");
    REQUIRE_FALSE(missing);
    CHECK(missing.error().code == "PRJ-OPEN");
    // the project option is checked
    auto badOpt = parseProjectJson(
        R"({"format":"opencdc-project","version":1,"name":"x","sources":["src/a.v"],"options":{"topSelection":"first"}})",
        dir.path());
    REQUIRE_FALSE(badOpt);
    auto badFlag = parseProjectJson(
        R"({"format":"opencdc-project","version":1,"name":"x","sources":["src/a.v"],"verilogFilesSystemVerilog":1})",
        dir.path());
    REQUIRE_FALSE(badFlag);
}

TEST_CASE("Gowin project: the analysis with the Gowin cells, the deepest root as the top", "[engine][gowin]") {
    test::TempDir dir;
    // nestang: a PLL output divided by CLKDIV, a serializer, an LVDS buffer; an unused root
    // module instantiates a Xilinx cell (dsp.v: FirFilter -> Mac -> DSP48A1)
    dir.write("src/top.v",
              "module top(input clk27, input [9:0] d, output p, output n);\n"
              "  wire fast, pix, ser;\n"
              "  rPLL #(.FCLKIN(\"27\"), .IDIV_SEL(3), .FBDIV_SEL(54)) pll (.CLKIN(clk27), .CLKOUT(fast));\n"
              "  CLKDIV #(.DIV_MODE(\"5\")) div (.HCLKIN(fast), .RESETN(1'b1), .CALIB(1'b0), .CLKOUT(pix));\n"
              "  reg [9:0] word;\n"
              "  always @(posedge pix) word <= d;\n"
              "  OSER10 s (.Q(ser), .D0(word[0]), .D1(word[1]), .D2(word[2]), .D3(word[3]), .D4(word[4]),\n"
              "            .D5(word[5]), .D6(word[6]), .D7(word[7]), .D8(word[8]), .D9(word[9]), .PCLK(pix),\n"
              "            .FCLK(fast), .RESET(1'b0));\n"
              "  ELVDS_OBUF b (.I(ser), .O(p), .OB(n));\n"
              "  sub u1 (); sub u2 ();\n"
              "endmodule\n"
              "module sub; leaf l (); endmodule\n"
              "module leaf; endmodule\n"
              "module unused_root(input clk); mac m (.clk(clk)); endmodule\n"
              "module mac(input clk); DSP48A1 dsp (.CLK(clk)); endmodule\n");
    dir.write("p.gprj", gprj("<File path=\"src/top.v\" type=\"file.verilog\" enable=\"1\"/>\n"));
    auto cfg = loadProjectFile(dir.path() / "p.gprj");
    REQUIRE(cfg);
    const auto r = run(cfg.value());
    REQUIRE(r->cdc);
    CHECK(count(*r, "FE-AUTO-TOP") == 1);
    CHECK(count(*r, "FE-UNKNOWN-MODULE") == 0); // DSP48A1 is only in the root not analyzed
    const auto auto_top = std::ranges::find(r->diagnostics, "FE-AUTO-TOP", &Diagnostic::code);
    REQUIRE(auto_top != r->diagnostics.end());
    CHECK(auto_top->message.find("'top' is the top") != std::string::npos);
    CHECK(std::ranges::any_of(auto_top->notes, [](const std::string& n) { return n == "not analyzed: unused_root"; }));
    // pix = fast / 5, both derived from clk27
    REQUIRE(r->clocks);
    const auto pix = std::ranges::find_if(r->clocks->clocks, [](const auto& c) { return c.name == "top.div.CLKOUT"; });
    REQUIRE(pix != r->clocks->clocks.end());
    const auto fast = std::ranges::find_if(r->clocks->clocks, [](const auto& c) { return c.name == "top.pll.CLKOUT"; });
    REQUIRE(fast != r->clocks->clocks.end());
    REQUIRE(pix->periodNs);
    REQUIRE(fast->periodNs);
    CHECK(*pix->periodNs > 4.9 * *fast->periodNs);
    CHECK(*pix->periodNs < 5.1 * *fast->periodNs);
    CHECK(r->cdc->stats.unsynchronized == 0); // the serializer's load is a related-clock transfer

    // negative: outside a Gowin project the generic names stay unknown modules, and
    // without a top every root is analyzed
    ProjectConfig plain;
    plain.name = "plain";
    plain.sources = {dir.path() / "src/top.v"};
    plain.sourceLibraries = {""};
    plain.options.blackBoxUnknownModules = false;
    const auto p = run(plain);
    CHECK(count(*p, "FE-AUTO-TOP") == 0);
    CHECK(std::ranges::any_of(p->diagnostics, [](const Diagnostic& d) {
        return d.isError() && d.message.find("'CLKDIV'") != std::string::npos;
    }));
    CHECK(std::ranges::any_of(p->diagnostics, [](const Diagnostic& d) {
        return d.isError() && d.message.find("'DSP48A1'") != std::string::npos;
    }));
    CHECK(frontend::PrimitiveLibrary::instance().gowinOnly("OSER10"));
    CHECK_FALSE(frontend::PrimitiveLibrary::instance().gowinOnly("rPLL"));
}

TEST_CASE("Gowin project: SystemVerilog in .v files, an input port driven by its module", "[engine][gowin]") {
    test::TempDir dir;
    // nestang hw_uart.v: a typedef in a .v file; autofire.v: 'input reg out' assigned in the module
    dir.write("src/top.v", "typedef logic [7:0] BYTE;\n"
                           "module top(input clk, input btn, output o, output BYTE q);\n"
                           "  fire f (.clk(clk), .btn(btn), .out(o));\n"
                           "  always_ff @(posedge clk) q <= 8'd1;\n"
                           "endmodule\n"
                           "module fire(input clk, input btn, input reg out);\n"
                           "  always @(posedge clk) out <= btn ? ~out : 1'b0;\n"
                           "endmodule\n");
    ProjectConfig cfg;
    cfg.name = "kw";
    cfg.top = "top";
    cfg.sources = {dir.path() / "src/top.v"};
    cfg.sourceLibraries = {""};
    cfg.language = frontend::LanguageStd::SystemVerilog2017;
    cfg.verilogFilesSystemVerilog = true;
    const auto r = run(cfg);
    CHECK(std::ranges::none_of(r->diagnostics, [](const Diagnostic& d) { return d.isError(); }));
    REQUIRE(r->cdc);
    CHECK(count(*r, "FE-NET-PROCEDURAL-ASSIGN") == 1);
    const auto w = std::ranges::find(r->diagnostics, "FE-NET-PROCEDURAL-ASSIGN", &Diagnostic::code);
    CHECK(w->message.find("input port 'out'") != std::string::npos);

    // negative: as in Vivado, a .v file of a SystemVerilog project keeps the Verilog keywords
    cfg.verilogFilesSystemVerilog = false;
    const auto v = run(cfg);
    CHECK(std::ranges::any_of(v->diagnostics, [](const Diagnostic& d) { return d.isError(); }));

    // negative: an input that is not declared 'reg' and is assigned stays an error
    dir.write("src/bad.sv", "module bad(input clk, input x); always @(posedge clk) x <= 1'b0; endmodule\n");
    ProjectConfig bad;
    bad.name = "bad";
    bad.top = "bad";
    bad.sources = {dir.path() / "src/bad.sv"};
    bad.sourceLibraries = {""};
    bad.language = frontend::LanguageStd::SystemVerilog2017;
    const auto b = run(bad);
    CHECK(std::ranges::any_of(b->diagnostics, [](const Diagnostic& d) { return d.isError(); }));
    CHECK(count(*b, "FE-NET-PROCEDURAL-ASSIGN") == 0);
}

TEST_CASE("Gowin project: the internal oscillator OSC", "[engine][gowin]") {
    test::TempDir dir;
    dir.write("src/top.v", "module top(input clk, input d, output reg q);\n"
                           "  wire o; reg a;\n"
                           "  OSC #(.FREQ_DIV(10), .DEVICE(\"GW2AR-18C\")) osc (.OSCOUT(o));\n"
                           "  always @(posedge clk) a <= d;\n"
                           "  always @(posedge o) q <= a;\n"
                           "endmodule\n");
    dir.write("p.gprj", gprj("<File path=\"src/top.v\" type=\"file.verilog\" enable=\"1\"/>\n"));
    auto cfg = loadProjectFile(dir.path() / "p.gprj");
    REQUIRE(cfg);
    const auto r = run(cfg.value());
    REQUIRE(r->clocks);
    const auto osc = std::ranges::find_if(r->clocks->clocks, [](const auto& c) { return c.name == "top.osc.OSCOUT"; });
    REQUIRE(osc != r->clocks->clocks.end());
    REQUIRE(osc->periodNs);
    CHECK(*osc->periodNs == 40.0); // 250 MHz / 10
    REQUIRE(r->cdc);
    CHECK(r->cdc->stats.unsynchronized == 1);
}

TEST_CASE("Gowin projects accept the shipped Vlg_Std_2001 spelling", "[engine][gowin]") {
    test::TempDir dir;
    const auto file = dir.write("video.gprj", gprj("        <File path=\"top.v\" type=\"file.verilog\" enable=\"1\"/>\n"));
    dir.write("top.v", "module top(input clk, output reg q); always @(posedge clk) q <= ~q; endmodule\n");
    for (const auto* standard : {"Vlg_Std_2001", "Vlg_Std_V2001", "unknown_standard"}) {
        INFO(standard);
        dir.write("impl/project_process_config.json", std::string("{\"Verilog_Standard\":\"") + standard + "\"}");
        const auto result = projectFromGprjFile(file);
        REQUIRE(result.ok());
        CHECK(result.value().language == frontend::LanguageStd::Verilog2001);
        CHECK_FALSE(result.value().verilogFilesSystemVerilog);
        CHECK(hasNote(result.value(), "PRJ-GPRJ-CONFIG", "not known") == (std::string(standard) == "unknown_standard"));
    }
}

TEST_CASE("Gowin SP RAM retains asynchronous data crossings and clocked outputs", "[engine][gowin][primitives]") {
    test::TempDir dir;
    const auto source = dir.write("top.v", R"(
module top(input a, b, input [7:0] d, input [13:0] addr, input rst, wre, output [31:0] q);
reg [7:0] src;
always @(posedge b) src <= d;
SP #(.BIT_WIDTH(8), .READ_MODE(1), .RESET_MODE("ASYNC")) ram (
.CLK(a), .CE(1'b1), .OCE(1'b1), .RESET(rst), .WRE(wre), .BLKSEL(3'b000), .AD(addr), .DI({24'b0,src}), .DO(q));
endmodule
)");
    ProjectConfig cfg;
    cfg.top = "top";
    cfg.sources = {source};
    cfg.options.gowinPrimitives = true;
    cfg.constraints = {dir.write("clocks.sdc", "create_clock -name a -period 10 [get_ports a]\n"
                                            "create_clock -name b -period 15 [get_ports b]\n"
                                            "set_clock_groups -asynchronous -group a -group b\n")};
    const auto result = run(cfg);
    REQUIRE_FALSE(result->hasErrors());
    REQUIRE(result->cdc);
    CHECK(count(*result, "FE-UNKNOWN-MODULE") == 0);
    REQUIRE(result->clocks);
    CHECK(result->clocks->unresolvedRegisters() == 0);
    CHECK(std::ranges::any_of(result->cdc->paths, [](const auto& p) {
        return p.srcName.find("src") != std::string::npos && p.srcClockName == "b" && p.dstClockName == "a";
    }));
    // Outside Gowin projects, the generic SP name has no RAM model.
    cfg.options.gowinPrimitives = false;
    const auto unknown = run(cfg);
    REQUIRE(unknown->cdc);
    CHECK(std::ranges::any_of(unknown->cdc->uncheckedModuleConnections, [](const auto& row) {
        return row.module == "SP" && row.instance == "top.ram";
    }));
}

TEST_CASE("Gowin encrypted FIFO uses IPC and rejects unsupported configurations", "[engine][gowin][fifo]") {
    test::TempDir dir;
    dir.write("video_fifo.ipc", fifoIpc);
    dir.write("video_fifo.v", protectedFifo(false));
    const auto top = dir.write("top.v", R"(
module top(input a,b,rst, input [7:0] d, input we,re, output [7:0] q, output full,empty);
video_fifo u(.WrClk(a),.RdClk(b),.Reset(rst),.Data(d),.WrEn(we),.RdEn(re),.Q(q),.Full(full),.Empty(empty));
endmodule
)");
    ProjectConfig cfg;
    cfg.top = "top";
    cfg.sources = {top, dir.path() / "video_fifo.v"};
    cfg.options.gowinPrimitives = true;
    cfg.constraints = {dir.write("clocks.sdc", "create_clock -name a -period 10 [get_ports a]\n"
                                            "create_clock -name b -period 15 [get_ports b]\n"
                                            "set_clock_groups -asynchronous -group a -group b\n")};
    auto result = run(cfg);
    REQUIRE_FALSE(result->hasErrors());
    CHECK(count(*result, "FE-GOWIN-IP-MODEL") == 1);
    REQUIRE(result->cdc);
    CHECK(result->cdc->stats.synchronized > 0);
    // An unsupported mode must never silently receive the standard model.
    dir.write("video_fifo.ipc", replaceExpected(fifoIpc, "RDEN_CTRL=false", "RDEN_CTRL=true"));
    result = run(cfg);
    CHECK(result->hasErrors());
    CHECK(count(*result, "FE-GOWIN-IP") == 1);
    CHECK(count(*result, "FE-GOWIN-IP-MODEL") == 0);
    // Clear HDL with an IPC sidecar is analyzed as supplied, without replacement.
    dir.write("video_fifo.ipc", fifoIpc);
    dir.write("video_fifo.v", "module video_fifo; missing_user_core u(); endmodule\n");
    result = run(cfg);
    CHECK(result->hasErrors());
    CHECK(count(*result, "FE-GOWIN-IP-MODEL") == 0);
    // Without Gowin mode the encrypted source remains unresolved as well.
    cfg.options.gowinPrimitives = false;
    result = run(cfg);
    CHECK(result->hasErrors());
}

TEST_CASE("Gowin FIFO occupancy ports use the clock and width of their public interface", "[engine][gowin][fifo]") {
    test::TempDir dir;
    auto ipc = replaceExpected(fifoIpc, "COUNT_R=false\nCOUNT_W=false", "COUNT_R=true\nCOUNT_W=true");
    ipc = replaceExpected(ipc, "EN_ALEMPTY=false", "EN_ALEMPTY=true\nALEMPTY=0\nALEMPTY_SET=1");
    dir.write("video_fifo.ipc", ipc);
    const auto fifo = dir.write("video_fifo.v", protectedFifo(true));
    const auto top = dir.write("top.v", R"(
module top(input a,b,rst, input [7:0] d, input we,re, output [7:0] q, output full,empty,
           output reg [10:0] read_wcount, write_rcount, output reg write_almost_empty);
wire [10:0] wcount, rcount;
wire almost_empty;
video_fifo u(d, rst, a, b, we, re, wcount, rcount, almost_empty, q, empty, full);
always @(posedge a) begin write_rcount <= rcount; write_almost_empty <= almost_empty; end
always @(posedge b) read_wcount <= wcount;
endmodule
)");
    ProjectConfig cfg;
    cfg.top = "top";
    cfg.sources = {top, fifo};
    cfg.options.gowinPrimitives = true;
    cfg.constraints = {dir.write("clocks.sdc", "create_clock -name a -period 10 [get_ports a]\n"
                                            "create_clock -name b -period 15 [get_ports b]\n"
                                            "set_clock_groups -asynchronous -group a -group b\n")};
    const auto result = run(cfg);
    REQUIRE_FALSE(result->hasErrors());
    REQUIRE(result->cdc);
    CHECK(count(*result, "FE-GOWIN-IP-MODEL") == 1);
    CHECK(std::ranges::any_of(result->diagnostics, [](const Diagnostic& d) {
        return d.code == "FE-GOWIN-IP-MODEL" && d.message.find("depth 1024") != std::string::npos;
    }));
    auto crossing = [&](std::string_view source, std::string_view destination, std::string_view from,
                        std::string_view to, unsigned width) {
        return std::ranges::any_of(result->cdc->paths, [&](const auto& p) {
            return p.srcName.ends_with(source) && p.dstName.ends_with(destination) &&
                   p.srcClockName == from && p.dstClockName == to && p.width == width &&
                   p.syncStages == 1 && p.status == cdc::AnalysisStatus::Violation;
        });
    };
    CHECK(crossing(".oc_status_Wnum", ".read_wcount", "a", "b", 11));
    CHECK(crossing(".oc_status_Rnum", ".write_rcount", "b", "a", 11));
    CHECK(crossing(".oc_status_Almost_Empty", ".write_almost_empty", "b", "a", 1));

    const std::pair<std::string, std::string> staleWrappers[] = {
        {"output [10:0] Wnum", "output [9:0] Wnum"},
        {".WrClk(WrClk)", ".WrClk(RdClk)"},
        {"endmodule", "endmodule\nmodule unrelated; endmodule"},
    };
    for (const auto& [before, after] : staleWrappers) {
        dir.write("video_fifo.v", replaceExpected(protectedFifo(true), before, after));
        const auto rejected = run(cfg);
        CHECK(rejected->hasErrors());
        CHECK_FALSE(rejected->cdc);
        CHECK(count(*rejected, "FE-GOWIN-IP") == 1);
        CHECK(count(*rejected, "FE-GOWIN-IP-MODEL") == 0);
    }
    dir.write("video_fifo.v", protectedFifo(true));
    for (const auto* threshold : {"1024", "-1", "dynamic"}) {
        dir.write("video_fifo.ipc", replaceExpected(ipc, "ALEMPTY_SET=1", std::string("ALEMPTY_SET=") + threshold));
        const auto rejected = run(cfg);
        CHECK(count(*rejected, "FE-GOWIN-IP") == 1);
        CHECK_FALSE(rejected->cdc);
    }
}

TEST_CASE("Gowin FIFO registered Q uses its read clock and configured read enable", "[engine][gowin][fifo]") {
    test::TempDir dir;
    const auto registered = replaceExpected(fifoIpc, "OUTPUT_REG=false", "OUTPUT_REG=true");
    const auto fifo = dir.write("video_fifo.v", protectedFifo(false));
    const auto top = dir.write("top.v", R"(
module top(input a,b,rst, input [7:0] d, input we, request, output reg [7:0] observed);
wire [7:0] q;
reg read_request;
always @(posedge a) begin
    read_request <= request;
    observed <= q;
end
video_fifo u(.WrClk(a), .RdClk(b), .Reset(rst), .Data(d), .WrEn(we), .RdEn(read_request),
             .Q(q), .Full(), .Empty());
endmodule
)");
    ProjectConfig cfg;
    cfg.top = "top";
    cfg.sources = {top, fifo};
    cfg.options.gowinPrimitives = true;
    cfg.constraints = {dir.write("clocks.sdc", "create_clock -name a -period 10 [get_ports a]\n"
                                            "create_clock -name b -period 15 [get_ports b]\n"
                                            "set_clock_groups -asynchronous -group a -group b\n")};
    for (const bool readEnableControl : {false, true}) {
        CAPTURE(readEnableControl);
        dir.write("video_fifo.ipc", readEnableControl
                                        ? replaceExpected(registered, "RDEN_CTRL=false", "RDEN_CTRL=true")
                                        : registered);
        const auto result = run(cfg);
        REQUIRE_FALSE(result->hasErrors());
        REQUIRE(result->cdc);
        CHECK(count(*result, "FE-GOWIN-IP-MODEL") == 1);
        CHECK(std::ranges::any_of(result->cdc->paths, [](const auto& path) {
            return path.srcName == "top.u.oc_registered_q" && path.dstName == "top.observed" &&
                   path.srcClockName == "b" && path.dstClockName == "a" && path.width == 8;
        }));
        CHECK(std::ranges::any_of(result->cdc->paths, [](const auto& path) {
            return path.srcName == "top.read_request" && path.dstName == "top.u.oc_registered_q" &&
                   path.srcClockName == "a" && path.dstClockName == "b" && path.pin == cdc::Pin::Enable;
        }) == readEnableControl);
    }
    dir.write("video_fifo.ipc", replaceExpected(registered, "IMPL=0", "IMPL=1"));
    const auto unsupported = run(cfg);
    CHECK(unsupported->hasErrors());
    CHECK_FALSE(unsupported->cdc);
    CHECK(count(*unsupported, "FE-GOWIN-IP") == 1);
    CHECK(count(*unsupported, "FE-GOWIN-IP-MODEL") == 0);
}

TEST_CASE("Gowin and Microchip PLL models remain distinct", "[engine][gowin][primitives]") {
    const auto& library = frontend::PrimitiveLibrary::instance();
    const auto gowin = library.verilogModel("PLL", true);
    const auto microchip = library.verilogModel("PLL", false);
    CHECK(gowin.find("parameter integer MDIV_SEL") != std::string::npos);
    CHECK(gowin.find("VCOFREQUENCY") == std::string::npos);
    CHECK(microchip.find("VCOFREQUENCY") != std::string::npos);
    CHECK(microchip.find("MDIV_SEL") == std::string::npos);
    CHECK_FALSE(library.gowinOnly("PLL")); // both vendors own this name
    test::TempDir dir;
    ProjectConfig cfg;
    cfg.top = "top";
    cfg.options.gowinPrimitives = true;
    cfg.sources = {dir.write("top.v", R"(
module top(input clk, input d, output reg a,b);
wire p0,p1;
PLL #(.FCLKIN("50"), .IDIV_SEL(1), .FBDIV_SEL(1), .MDIV_SEL(18),
      .ODIV0_SEL(100), .ODIV1_SEL(50), .CLKOUT1_EN("TRUE")) u (
.CLKIN(clk), .CLKOUT0(p0), .CLKOUT1(p1));
always @(posedge p0) a <= d;
always @(posedge p1) b <= a;
endmodule
)")};
    const auto result = run(cfg);
    REQUIRE_FALSE(result->hasErrors());
    REQUIRE(result->clocks);
    CHECK(result->clocks->unresolvedRegisters() == 0);
    bool found9 = false, found18 = false;
    for (const auto& clock : result->clocks->clocks) {
        if (!clock.periodNs) continue;
        if (clock.name.ends_with("CLKOUT0")) { CHECK(*clock.periodNs > 111.11); CHECK(*clock.periodNs < 111.12); found9 = true; }
        if (clock.name.ends_with("CLKOUT1")) { CHECK(*clock.periodNs > 55.55); CHECK(*clock.periodNs < 55.56); found18 = true; }
    }
    CHECK(found9);
    CHECK(found18);
    REQUIRE(result->cdc);
    CHECK(result->cdc->stats.paths == 0); // outputs from the same PLL are related
}

TEST_CASE("Arora V PLL static bypasses and cascades retain the reference clock", "[engine][gowin][primitives]") {
    test::TempDir dir;
    ProjectConfig cfg;
    cfg.top = "top";
    cfg.options.gowinPrimitives = true;
    const std::string rtl = R"(
module top(input ref_clk, aux_clk, input d, output reg s, a, b, c, e, f);
wire pre, post, cascade, post6, pre4;
PLL #(.FCLKIN("50"), .MDIV_SEL(16), .ODIV0_SEL(5), .ODIV0_FRAC_SEL(4),
      .CLKOUT1_EN("TRUE"), .DYN_ODIV1_SEL("TRUE"), .CLKOUT4_EN("TRUE"), .ODIV4_SEL(4),
      .CLKOUT6_EN("TRUE"), .ODIV6_SEL(8)) pll (
      .CLKIN(ref_clk), .CLKOUT0(pre), .CLKOUT1(post),
      .CLKOUT4(cascade), .CLKOUT6(post6));
defparam pll.CLK0_IN_SEL = 1'b1;
defparam pll.CLK1_OUT_SEL = 1'b1;
defparam pll.CLK4_IN_SEL = 2'b01;
defparam pll.CLK6_IN_SEL = 1'b0;
defparam pll.CLK6_OUT_SEL = 1'b1;
PLL #(.FCLKIN("50"), .CLKOUT4_EN("TRUE"), .ODIV4_SEL(6),
      .CLKFB_SEL("EXTERNAL")) ref_only (.CLKIN(ref_clk), .CLKOUT4(pre4));
defparam ref_only.CLK4_IN_SEL = 2'b10;
always @(posedge ref_clk) s <= d;
always @(posedge pre) a <= s;
always @(negedge post) b <= s;
always @(posedge cascade) c <= s;
always @(posedge post6) e <= s;
always @(posedge pre4) f <= s;
endmodule
)";
    const std::string constraints = "create_clock -name ref_clk -period 20 [get_ports ref_clk]\n"
                                    "set_input_delay -clock ref_clk 1 [get_ports d]\n";
    cfg.sources = {dir.write("top.v", rtl)};
    cfg.constraints = {dir.write("clocks.sdc", constraints)};
    const auto result = run(cfg);
    REQUIRE_FALSE(result->hasErrors());
    REQUIRE(result->clocks);
    REQUIRE(result->cdc);
    CHECK(count(*result, "CLK-VENDOR-UNVERIFIED") == 0);
    const auto root = result->clocks->find("ref_clk");
    REQUIRE(root);
    const std::pair<std::string_view, double> expected[] = {
        {"top.pll.CLKOUT0", 110.0}, {"top.pll.CLKOUT1", 20.0},
        {"top.pll.CLKOUT4", 40.0}, {"top.pll.CLKOUT6", 20.0},
        {"top.ref_only.CLKOUT4", 120.0},
    };
    for (const auto& [name, period] : expected) {
        CAPTURE(name);
        const auto id = result->clocks->find(name);
        REQUIRE(id);
        const auto& clk = result->clocks->clocks[id->index()];
        CHECK(clk.master == *root);
        CHECK(clk.periodNs == period);
        CHECK(result->clocks->relation(*root, *id) == clock::ClockRelation::Synchronous);
    }
    const auto falling = result->clocks->find("top.pll.CLKOUT1");
    REQUIRE(falling);
    CHECK(result->clocks->clocks[falling->index()].negedgeRegisters == 1);
    CHECK(result->clocks->unresolvedRegisters() == 0);
    CHECK(result->cdc->stats.paths == 0);
    CHECK(evaluateAcceptance(*result).passed());

    cfg.sources = {dir.write("top.v", replaceExpected(rtl, "ref_only (.CLKIN(ref_clk)", "ref_only (.CLKIN(aux_clk)"))};
    cfg.constraints = {dir.write("clocks.sdc", constraints +
        "create_clock -name aux -period 20 [get_ports aux_clk]\n"
        "set_clock_groups -asynchronous -group ref_clk -group aux\n")};
    const auto independent = run(cfg);
    REQUIRE_FALSE(independent->hasErrors());
    REQUIRE(independent->cdc);
    REQUIRE(independent->cdc->paths.size() == 1);
    const auto& path = independent->cdc->paths.front();
    CHECK(path.srcName == "top.s");
    CHECK(path.dstName == "top.f");
    CHECK(path.srcClockName == "ref_clk");
    CHECK(path.dstClockName == "top.ref_only.CLKOUT4");
}

TEST_CASE("Arora V PLL variable or invalid rates remain unverified with or without SDC",
          "[engine][gowin][primitives]") {
    test::TempDir dir;
    ProjectConfig cfg;
    cfg.top = "top";
    cfg.options.gowinPrimitives = true;
    for (const std::string params : {
             ".DYN_ODIV6_SEL(\"TRUE\")", ".SSC_EN(\"TRUE\")", ".CLKFB_SEL(\"EXTERNAL\")",
             ".IDIV_SEL(0)", ".MDIV_SEL(128), .MDIV_FRAC_SEL(1)", ".ODIV4_SEL(129)",
         }) {
        cfg.sources = {dir.write("top.v", R"(
module top(input ref_clk, output reg q = 0);
wire cascade;
PLL #(.CLKOUT4_EN("TRUE"), .CLK4_IN_SEL(2'b01), )" + params + R"() pll (
    .CLKIN(ref_clk), .CLKOUT4(cascade));
always @(posedge cascade) q <= ~q;
endmodule
)")};
        for (const bool constrained : {false, true}) {
            CAPTURE(params, constrained);
            cfg.constraints = {dir.write("clocks.sdc",
                "create_clock -name ref_clk -period 20 [get_ports ref_clk]\n" +
                std::string(constrained ? "create_clock -name declared -period 40 [get_pins pll/CLKOUT4]\n" : ""))};
            const auto result = run(cfg);
            REQUIRE_FALSE(result->hasErrors());
            REQUIRE(result->clocks);
            REQUIRE(result->cdc);
            const auto id = result->clocks->find(constrained ? "declared" : "top.pll.CLKOUT4");
            REQUIRE(id);
            const auto& clk = result->clocks->clocks[id->index()];
            CHECK(clk.kind == (constrained ? clock::ClockKind::Constraint : clock::ClockKind::BlackBox));
            CHECK(clk.blackBoxSources.empty());
            CHECK(clk.periodNs.has_value() == constrained);
            CHECK_FALSE(clk.master.valid());
            CHECK(clk.registers() == 1);
            CHECK(result->cdc->stats.paths == 0);
            CHECK(count(*result, "CLK-VENDOR-UNVERIFIED") == 1);
            const auto acceptance = evaluateAcceptance(*result);
            REQUIRE(acceptance.blockers.size() == 1);
            CHECK(acceptance.blockers.front().code == "analysis-warnings");
        }
    }
}

TEST_CASE("Gowin netlist cells preserve enabled data and reset crossings", "[engine][gowin][primitives]") {
    test::TempDir dir;
    const auto netlist = dir.write("netlist.vo", R"(
module top(input src_clk, dst_clk, d, e, r, output q0, q1, q2, q3);
reg data_q, enable_q, reset_q;
always @(posedge src_clk) begin
    data_q <= d;
    enable_q <= e;
    reset_q <= r;
end
wire lut_out, high;
VCC power(.V(high));
LUT2 #(.INIT(4'h6)) xor_gate(.I0(data_q), .I1(high), .F(lut_out));
DFFCE async_clear(.D(lut_out), .CLK(dst_clk), .CE(enable_q), .CLEAR(reset_q), .Q(q0));
DFFPE async_set(.D(lut_out), .CLK(dst_clk), .CE(enable_q), .PRESET(reset_q), .Q(q1));
DFFRE sync_clear(.D(lut_out), .CLK(dst_clk), .CE(enable_q), .RESET(reset_q), .Q(q2));
DFFSE sync_set(.D(lut_out), .CLK(dst_clk), .CE(enable_q), .SET(reset_q), .Q(q3));
GSR global_reset(.GSRI(high));
endmodule
)");
    ProjectConfig cfg;
    cfg.top = "top";
    cfg.sources = {netlist};
    cfg.constraints = {dir.write("clocks.sdc", "create_clock -name a -period 10 [get_ports src_clk]\n"
                                            "create_clock -name b -period 15 [get_ports dst_clk]\n"
                                            "set_clock_groups -asynchronous -group a -group b\n")};
    const auto generic = run(cfg);
    REQUIRE(generic->cdc);
    CHECK(count(*generic, "FE-BLACKBOX-MODULE") > 0);
    cfg.options.gowinPrimitives = true;
    const auto gowin = run(cfg);
    REQUIRE_FALSE(gowin->hasErrors());
    CHECK(count(*gowin, "FE-PRIMITIVE-PORT") == 1);
    REQUIRE(gowin->cdc);
    const auto crosses = [&](std::string_view source, std::string_view destination, cdc::Pin pin) {
        return std::ranges::any_of(gowin->cdc->paths, [&](const auto& path) {
            return path.srcName == source && path.pin == pin && path.srcClockName == "a" && path.dstClockName == "b" &&
                   (path.dstName == destination || std::ranges::find(path.groupMembers, destination) != path.groupMembers.end());
        });
    };
    CHECK(crosses("top.data_q", "top.async_clear.Q", cdc::Pin::Data));
    CHECK(crosses("top.enable_q", "top.async_clear.Q", cdc::Pin::Enable));
    CHECK(crosses("top.reset_q", "top.async_clear.Q", cdc::Pin::AsyncReset));
    CHECK(crosses("top.reset_q", "top.async_set.Q", cdc::Pin::AsyncReset));
    CHECK(crosses("top.reset_q", "top.sync_clear.Q", cdc::Pin::SyncReset));
    CHECK(crosses("top.reset_q", "top.sync_set.Q", cdc::Pin::SyncReset));

    dir.write("netlist.vo", R"(
module top(output [31:0] data);
SDPB #(.BIT_WIDTH_0(3)) invalid_ram(.DO(data));
endmodule
)");
    cfg.options.blackBoxUnknownModules = false;
    const auto invalid = run(cfg);
    CHECK(invalid->hasErrors());
    CHECK_FALSE(invalid->cdc);
    CHECK(count(*invalid, "FE-UNKNOWN-MODULE") > 0);
}

TEST_CASE("Original Gowin DDR3 constraint reaches the flattened divider output", "[engine][gowin][constraints]") {
    test::TempDir dir;
    const auto model = dir.write("top.vo", R"(
module top(input memory_clk, d, output reg q);
wire dma_clk;
ddr u_ddr3(.memory_clk(memory_clk), .clk_out(dma_clk));
always @(posedge dma_clk) q <= d;
endmodule
module ddr(input memory_clk, output clk_out);
CLKDIV #(.DIV_MODE("4")) \gw3_top/u_ddr_phy_top/fclkdiv
    (.CLKOUT(clk_out), .HCLKIN(memory_clk), .RESETN(1'b1), .CALIB(1'b0));
endmodule
)");
    ProjectConfig cfg;
    cfg.top = "top";
    cfg.sources = {model};
    cfg.options.gowinPrimitives = true;
    cfg.constraints = {dir.write("clocks.sdc", R"(
create_clock -name mem_clk -period 2.5 [get_ports memory_clk]
create_generated_clock -name clk_x1 -source [get_nets {memory_clk}] -master_clock mem_clk -divide_by 4 -multiply_by 1 [get_pins {u_ddr3/gw3_top/u_ddr_phy_top/fclkdiv/CLKOUT}]
set_input_delay -clock clk_x1 0 [get_ports d]
)")};
    const auto result = run(cfg);
    REQUIRE_FALSE(result->hasErrors());
    CHECK(count(*result, "CON-UNMATCHED") == 0);
    REQUIRE(result->clocks);
    CHECK(result->clocks->unresolvedRegisters() == 0);
    const auto& clocks = result->clocks->clocks;
    const auto dma = std::ranges::find(clocks, "clk_x1", &clock::Clock::name);
    REQUIRE(dma != clocks.end());
    REQUIRE(dma->periodNs);
    CHECK(*dma->periodNs == 10.0);
    REQUIRE(result->cdc);
    CHECK(result->cdc->paths.empty());
}

TEST_CASE("Gowin DDR uses the external pad strobe for receive and a separate launch clock", "[engine][gowin][ddr]") {
    test::TempDir dir;
    const std::string source = R"(
module top(input tx_clk, dma_clk, rst, oe, tx_data, dq, inout strobe, strobe_n,
           output q0, q1, tx_q, tx_z);
wire pad_rx, rx_clk, tx_launch;
wire [2:0] waddr, raddr;
ELVDS_IOBUF pad(.IO(strobe), .IOB(strobe_n), .I(tx_q), .OEN(oe), .O(pad_rx));
DQS #(.DQS_MODE("X4")) phy(.DQSIN(pad_rx), .FCLK(tx_clk), .PCLK(dma_clk), .RESET(rst),
    .DQSR90(rx_clk), .DQSW270(tx_launch), .WPOINT(waddr), .RPOINT(raddr));
IDES8_MEM receive(.D(dq), .ICLK(rx_clk), .FCLK(tx_clk), .PCLK(dma_clk), .RESET(rst),
    .WADDR(waddr), .RADDR(raddr), .CALIB(1'b0), .Q0(q0), .Q1(q1));
OSER8_MEM #(.TCLK_SOURCE("DQSW270")) send(.D0(tx_data), .D1(tx_data), .D2(1'b0), .D3(1'b0),
    .D4(1'b0), .D5(1'b0), .D6(1'b0), .D7(1'b0), .TX0(oe), .TX1(1'b0), .TX2(1'b0), .TX3(1'b0),
    .PCLK(dma_clk), .FCLK(tx_clk), .TCLK(tx_launch), .RESET(rst), .Q0(tx_q), .Q1(tx_z));
endmodule
)";
    ProjectConfig cfg;
    cfg.options.gowinPrimitives = true;
    cfg.top = "top";
    cfg.sources = {dir.write("top.vo", source)};
    cfg.constraints = {dir.write("ports.sdc", R"(
create_clock -name mem_tx -period 2.5 [get_ports tx_clk]
create_clock -name mem_read -period 2.5 [get_ports strobe]
create_generated_clock -name dma -source [get_ports tx_clk] -divide_by 4 [get_ports dma_clk]
set_clock_groups -asynchronous -group mem_read -group {mem_tx dma}
set_input_delay -clock mem_read 0 [get_ports dq]
set_input_delay -clock dma 0 [get_ports {tx_data oe}]
)")};
    const auto result = run(cfg);
    REQUIRE_FALSE(result->hasErrors());
    CHECK(count(*result, "FE-GOWIN-DDR-TIMING") == 1);
    CHECK(count(*result, "FE-PRIMITIVE-PORT") == 0);
    REQUIRE(result->clocks);
    const auto& clocks = result->clocks->clocks;
    const auto read = std::ranges::find(clocks, "top.phy.DQSR90", &clock::Clock::name);
    const auto launch = std::ranges::find(clocks, "top.phy.DQSW270", &clock::Clock::name);
    REQUIRE(read != clocks.end());
    REQUIRE(launch != clocks.end());
    REQUIRE(read->master.valid());
    REQUIRE(launch->master.valid());
    CHECK(clocks[read->master.index()].name == "mem_read");
    CHECK(clocks[launch->master.index()].name == "mem_tx");
    CHECK(read->posedgeRegisters > 0);
    CHECK(read->negedgeRegisters > 0);
    CHECK(launch->posedgeRegisters > 0);
    CHECK(launch->negedgeRegisters > 0);
    REQUIRE(result->cdc);
    CHECK(std::ranges::any_of(result->cdc->paths, [](const auto& path) {
        return path.srcName.starts_with("top.receive.") && path.srcClockName.starts_with("top.phy.DQSR90") &&
               path.dstClockName == "dma" && path.pin == cdc::Pin::Data;
    }));

    dir.write("top.vo", replaceExpected(source, "DQS_MODE(\"X4\")", "DQS_MODE(\"X2_DDR3\")"));
    const auto unsupported = run(cfg);
    CHECK(unsupported->hasErrors());
    CHECK_FALSE(unsupported->cdc);
}

TEST_CASE("Gowin DVI TX IPC preserves the connected clocks and rejects a modified wrapper", "[engine][gowin][dvi]") {
    test::TempDir dir;
    const std::string ipc = "[General]\nipc_version=4\nfile=dvi_tx\nmodule=display_tx\ntarget_device=gw2ar18c-000\n"
                            "type=dvi_tx\nversion=1.0\n[Config]\nDISABLE_IO_INSERTION=true\nELVDS=false\nLANG=0\n"
                            "Synthesis_tool=GowinSynthesis\nTLVDS=true\n";
    dir.write("dvi_tx.ipc", ipc);
    const std::string wrapper = R"(
// fixture for the Gowin DVI TX generated interface
`pragma protect begin_protected
opaque
`pragma protect end_protected
module display_tx (I_rst_n,I_serial_clk,I_rgb_clk,I_rgb_vs,I_rgb_hs,I_rgb_de,
                   I_rgb_r,I_rgb_g,I_rgb_b,O_tmds_clk_p,O_tmds_clk_n,O_tmds_data_p,O_tmds_data_n);
input I_rst_n;
input I_serial_clk;
input I_rgb_clk;
input I_rgb_vs;
input I_rgb_hs;
input I_rgb_de;
input [7:0] I_rgb_r;
input [7:0] I_rgb_g;
input [7:0] I_rgb_b;
output O_tmds_clk_p;
output O_tmds_clk_n;
output [2:0] O_tmds_data_p;
output [2:0] O_tmds_data_n;
wire VCC;
wire GND;
\~rgb2dvi.display_tx rgb2dvi_inst (
    .I_rgb_clk(I_rgb_clk), .I_serial_clk(I_serial_clk), .I_rst_n(I_rst_n), .I_rgb_de(I_rgb_de),
    .I_rgb_vs(I_rgb_vs), .I_rgb_hs(I_rgb_hs), .I_rgb_r(I_rgb_r[7:0]), .I_rgb_g(I_rgb_g[7:0]),
    .I_rgb_b(I_rgb_b[7:0]), .O_tmds_clk_p(O_tmds_clk_p), .O_tmds_clk_n(O_tmds_clk_n),
    .O_tmds_data_p(O_tmds_data_p[2:0]), .O_tmds_data_n(O_tmds_data_n[2:0]));
VCC VCC_cZ (.V(VCC));
GND GND_cZ (.G(GND));
GSR GSR (.GSRI(VCC));
endmodule /* fixture */
)";
    dir.write("dvi_tx.v", wrapper);
    dir.write("top.v", R"(
module top(input pix, fast, input [7:0] r,g,b, input vs,hs,de, output reg [2:0] q);
wire clk_p, clk_n;
wire [2:0] data_p, data_n;
display_tx dvi(1'b1, fast, pix, vs, hs, de, r, g, b, clk_p, clk_n, data_p, data_n);
always @(posedge clk_p) q <= data_p;
endmodule
)");
    dir.write("clocks.sdc", "create_clock -name pix -period 10 [get_ports pix]\n"
                                             "create_clock -name fast -period 2 [get_ports fast]\n");
    const auto project = dir.write("video.gprj", gprj(
        "<File path=\"top.v\" type=\"file.verilog\" enable=\"1\"/>\n"
        "<File path=\"dvi_tx.v\" type=\"file.verilog\" enable=\"1\"/>\n"
        "<File path=\"clocks.sdc\" type=\"file.sdc\" enable=\"1\"/>\n"));
    auto cfg = loadProjectFile(project);
    REQUIRE(cfg);
    cfg.value().top = "top";

    const auto independent = run(cfg.value());
    REQUIRE_FALSE(independent->hasErrors());
    CHECK(count(*independent, "FE-GOWIN-IP-MODEL") == 1);
    REQUIRE(independent->clocks);
    CHECK(independent->clocks->unresolvedRegisters() == 0);
    CHECK(independent->clocks->clocks.size() == 2);
    REQUIRE(independent->cdc);
    CHECK(independent->cdc->stats.unknownRelation > 0);
    for (const std::string_view channel : {"r", "g", "b", "vs", "hs", "de"})
        CHECK(std::ranges::any_of(independent->cdc->paths, [&](const auto& path) {
            return path.srcName == "top.dvi.pixel_" + std::string(channel) &&
                   path.srcClockName == "pix" && path.dstClockName == "fast";
        }));
    CHECK(std::ranges::any_of(independent->cdc->paths, [](const auto& path) {
        return path.dstName == "top.q" && path.srcClockName == "fast" && path.dstClockName == "pix";
    }));

    dir.write("clocks.sdc", "create_clock -name fast -period 2 [get_ports fast]\n"
                            "create_generated_clock -name pix -source [get_ports fast] -divide_by 5 [get_ports pix]\n");
    const auto related = run(cfg.value());
    REQUIRE_FALSE(related->hasErrors());
    REQUIRE(related->cdc);
    CHECK(related->cdc->stats.paths == 0);

    const auto externalClockIpc = ipc + "USING_EXTERNAL_CLOCK=true\nRX_CLOCK_IN_FREQUENCY=40\n";
    dir.write("dvi_tx.ipc", externalClockIpc);
    const auto externalClock = run(cfg.value());
    REQUIRE_FALSE(externalClock->hasErrors());
    CHECK(count(*externalClock, "FE-GOWIN-IP-MODEL") == 1);
    REQUIRE(externalClock->cdc);
    CHECK(externalClock->cdc->stats.paths == 0);

    for (const std::string_view unsupportedClock : {"USING_EXTERNAL_CLOCK=true\n",
                                                    "USING_EXTERNAL_CLOCK=false\nRX_CLOCK_IN_FREQUENCY=40\n",
                                                    "USING_EXTERNAL_CLOCK=true\nRX_CLOCK_IN_FREQUENCY=60\n"}) {
        CAPTURE(unsupportedClock);
        dir.write("dvi_tx.ipc", ipc + std::string(unsupportedClock));
        const auto unsupported = run(cfg.value());
        CHECK(unsupported->hasErrors());
        CHECK_FALSE(unsupported->cdc);
        CHECK(count(*unsupported, "FE-GOWIN-IP") == 1);
        CHECK(count(*unsupported, "FE-GOWIN-IP-MODEL") == 0);
    }

    dir.write("dvi_tx.ipc", externalClockIpc);
    dir.write("dvi_tx.v", wrapper + "module another; endmodule\n");
    const auto modified = run(cfg.value());
    CHECK(modified->hasErrors());
    CHECK(count(*modified, "FE-GOWIN-IP") == 1);
    CHECK(count(*modified, "FE-GOWIN-IP-MODEL") == 0);

    dir.write("dvi_tx.v", wrapper);
    dir.write("dvi_tx.ipc", ipc + "extra_mode=true\n");
    const auto unsupported = run(cfg.value());
    CHECK(unsupported->hasErrors());
    CHECK(count(*unsupported, "FE-GOWIN-IP") == 1);
    CHECK(count(*unsupported, "FE-GOWIN-IP-MODEL") == 0);

    // A readable implementation with the same sidecar still takes precedence.
    dir.write("dvi_tx.ipc", ipc);
    dir.write("dvi_tx.v", "module display_tx(input rst,fast,pix,vs,hs,de, input [7:0] r,g,b, "
                          "output cp,cn, output [2:0] dp,dn); assign cp = pix; assign cn = ~pix; "
                          "assign dp = r[2:0]; assign dn = ~dp; endmodule\n");
    const auto readable = run(cfg.value());
    CHECK_FALSE(readable->hasErrors());
    CHECK(count(*readable, "FE-GOWIN-IP-MODEL") == 0);
}
