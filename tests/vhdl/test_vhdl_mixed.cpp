// Mixed-language designs (T8.4): Verilog instantiating VHDL and VHDL
// instantiating Verilog, parameters/generics and ports across the border,
// nesting that needs several elaboration rounds, and the error cases.

#include "../TestUtil.h"
#include "core/Diagnostic.h"
#include "frontend/Frontend.h"
#include "ir/Dump.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace opencdc;

namespace {

struct MixedRun {
    std::shared_ptr<const ir::Design> design;
    std::vector<Diagnostic> diags;
    frontend::ElaborationSummary summary;
    std::string dump;

    [[nodiscard]] std::size_t count(std::string_view code) const {
        return static_cast<std::size_t>(
            std::ranges::count_if(diags, [&](const Diagnostic& d) { return d.code == code; }));
    }
    [[nodiscard]] std::size_t errors() const {
        return static_cast<std::size_t>(std::ranges::count_if(diags, [](const Diagnostic& d) { return d.isError(); }));
    }
    [[nodiscard]] bool has(std::string_view text) const { return dump.find(text) != std::string::npos; }
};

MixedRun run(const std::vector<std::pair<std::string, std::string>>& files, std::string top,
             std::vector<std::pair<std::string, std::string>> params = {}, bool blackBoxUnknown = true,
             frontend::LanguageStd language = frontend::LanguageStd::Verilog2001) {
    test::TempDir dir;
    frontend::FrontendInput in;
    for (const auto& [name, text] : files)
        in.sourceFiles.push_back(dir.write(name, text));
    in.top = std::move(top);
    in.topParameters = std::move(params);
    in.blackBoxUnknownModules = blackBoxUnknown;
    in.language = language;
    CollectingDiagnosticSink sink;
    auto out = frontend::makeDefaultFrontend()->elaborate(in, sink);
    REQUIRE(out.ok());
    MixedRun r;
    r.design = out.value().design;
    r.summary = out.value().summary;
    r.diags = sink.take();
    if (r.design)
        r.dump = ir::dumpDesign(*r.design);
    for (const auto& d : r.diags)
        UNSCOPED_INFO(format(d));
    UNSCOPED_INFO(r.dump);
    return r;
}

const char* kVhdlSync = "library ieee; use ieee.std_logic_1164.all;\n"
                        "entity vsync is generic (W : positive := 1; INIT : std_logic := '0');\n"
                        "  port (clk : in std_logic; d : in std_logic_vector(W-1 downto 0);\n"
                        "        q : out std_logic_vector(W-1 downto 0)); end;\n"
                        "architecture rtl of vsync is\n"
                        "  signal s1, s2 : std_logic_vector(W-1 downto 0) := (others => INIT);\n"
                        "begin\n"
                        "  process (clk) begin if rising_edge(clk) then s1 <= d; s2 <= s1; end if; end process;\n"
                        "  q <= s2;\n"
                        "end;\n";

} // namespace

TEST_CASE("Mixed: Verilog top instantiates a VHDL entity with parameters", "[vhdl][mixed]") {
    auto r = run({{"vsync.vhd", kVhdlSync},
                  {"top.v", "module top(input clk_a, input clk_b, input [7:0] din, output [7:0] dout);\n"
                            "  reg [7:0] a;\n"
                            "  always @(posedge clk_a) a <= din;\n"
                            "  vsync #(.W(8), .INIT(1'b1)) u_sync (.clk(clk_b), .d(a), .q(dout));\n"
                            "endmodule\n"}},
                 "top");
    REQUIRE(r.design);
    CHECK(r.errors() == 0);
    CHECK(r.design->instances.size() == 2);
    CHECK(r.has("module vsync#(W=8, INIT='1')"));
    CHECK(r.has("inst u_sync : vsync (.clk(clk_b), .d(a), .q(dout))"));
    CHECK(r.has("wire [7:0] s1 init=8'b11111111"));
    REQUIRE(r.summary.topInstances.size() == 1);
    CHECK(r.summary.topInstances.front().children.front().definition == "vsync");
}

TEST_CASE("Mixed: VHDL input defaults use the specialization and preserve explicit actuals", "[vhdl][mixed]") {
    const auto r = run({{"sampler.vhd", R"(
        library ieee;
        use ieee.std_logic_1164.all;
        use ieee.numeric_std.all;
        entity sampler is
            generic (W : positive := 3; INIT : natural := 2);
            port (clk : in std_logic; d : in unsigned(W-1 downto 0) := to_unsigned(INIT, W);
                  q : out unsigned(W-1 downto 0); spare : out std_logic := '1'; required : in std_logic);
        end;
        architecture rtl of sampler is
        begin
            process (clk) begin if rising_edge(clk) then q <= d; end if; end process;
        end;
    )"}, {"top.sv", R"(
        module top(input clk, input [3:0] d, output [3:0] q0, q1, q2, q3, output [4:0] q4);
            sampler #(.W(4), .INIT(9)) omitted(.clk(clk), .q(q0));
            sampler #(4, 9) ordered(clk, , q1);
            sampler #(.W(4), .INIT(9)) wired(.clk(clk), .d(d), .q(q2));
            sampler #(.W(4), .INIT(9)) unknown(.clk(clk), .d(4'bxxxx), .q(q3));
            sampler #(.W(5), .INIT(3)) other(.clk(clk), .q(q4));
        endmodule
    )"}}, "top");
    REQUIRE(r.design);
    REQUIRE(r.errors() == 0);
    CHECK(r.has("inst omitted : sampler (.clk(clk), .d(4'b1001), .q(q0), .spare(), .required())"));
    CHECK(r.has("inst ordered : sampler (.clk(clk), .d(4'b1001), .q(q1)"));
    CHECK(r.has("inst wired : sampler (.clk(clk), .d(d), .q(q2)"));
    CHECK(r.has("inst unknown : sampler (.clk(clk), .d(4'bxxxx), .q(q3)"));
    CHECK(r.has("inst other : sampler (.clk(clk), .d(5'b00011), .q(q4)"));
}

TEST_CASE("Mixed: a defaulted VHDL record is split by field", "[vhdl][mixed][records]") {
    const auto r = run({{"sampler.vhd", R"(
        library ieee;
        use ieee.std_logic_1164.all;
        package types is
            type bus_t is record valid : std_logic; payload : std_logic_vector(3 downto 0); end record;
        end;
        library ieee;
        use ieee.std_logic_1164.all;
        use work.types.all;
        entity sampler is
            port (clk : in std_logic; d : in bus_t := (valid => '1', payload => "0110"); q : out bus_t);
        end;
        architecture rtl of sampler is
        begin
            process (clk) begin if rising_edge(clk) then q <= d; end if; end process;
        end;
    )"}, {"top.sv", "module top(input clk, output [4:0] q); sampler u(.clk(clk), .q(q)); endmodule\n"}}, "top");
    REQUIRE(r.design);
    REQUIRE(r.errors() == 0);
    CHECK(r.has(".d.valid(1'b1)"));
    CHECK(r.has(".d.payload(4'b0110)"));
}

TEST_CASE("Mixed: wildcard bindings use the instance scope and defer to named ports", "[vhdl][mixed]") {
    const auto r = run({{"vunit.vhd", R"(
        library ieee;
        use ieee.std_logic_1164.all;
        entity vunit is
            port (clk : in std_logic; d : in std_logic_vector(3 downto 0) := "1001";
                  q : out std_logic_vector(3 downto 0));
        end;
        architecture rtl of vunit is
        begin
            process (clk) begin if rising_edge(clk) then q <= d; end if; end process;
        end;
    )"}, {"top.sv", R"(
        module no_d(input clk, input [3:0] D, output [3:0] q);
            vunit inexact(.*);
        endmodule
        module top(input clk, input [3:0] d, other, output [3:0] q, q1, q2, q3, q4);
            vunit exact(.*);
            vunit explicit_arg(.*, .D(other), .q(q1));
            vunit explicit_open(.D(), .*, .q(q2));
            if (1) begin : nested
                wire [3:0] d = other;
                wire [3:0] q;
                vunit scoped(.*);
                assign q3 = q;
            end
            no_d fallback(.clk(clk), .D(other), .q(q4));
        endmodule
    )"}}, "top");
    REQUIRE(r.design);
    REQUIRE(r.errors() == 0);
    CHECK(r.has("inst exact : vunit (.clk(clk), .d(d), .q(q))"));
    CHECK(r.has("inst explicit_arg : vunit (.clk(clk), .d(other), .q(q1))"));
    CHECK(r.has("inst explicit_open : vunit (.clk(clk), .d(4'b1001), .q(q2))"));
    CHECK(r.has("inst nested.scoped : vunit (.clk(clk), .d(nested.d), .q(nested.q))"));
    CHECK(r.has("inst inexact : vunit (.clk(clk), .d(4'b1001), .q(q))"));
}

TEST_CASE("Mixed: a VHDL inout target must be a SystemVerilog net", "[vhdl][mixed]") {
    constexpr auto vhdl = R"(
        library ieee;
        use ieee.std_logic_1164.all;
        entity bridge is port (d : in std_logic; pad : inout std_logic; q : out std_logic); end;
        architecture rtl of bridge is
        begin
            pad <= d;
            q <= pad;
        end;
    )";
    const auto net = run({{"bridge.vhd", vhdl}, {"top.sv", R"(
        module top(input d, inout wire pad, output q);
            bridge u(.d(d), .pad(pad), .q(q));
        endmodule
    )"}}, "top");
    REQUIRE(net.design);
    CHECK(net.errors() == 0);
    CHECK(net.has("inst u : bridge (.d(d), .pad(pad), .q(q))"));

    const auto variable = run({{"bridge.vhd", vhdl}, {"top.sv", R"(
        module top(input d, output q);
            reg pad;
            bridge u(.d(d), .pad(pad), .q(q));
        endmodule
    )"}}, "top");
    CHECK(variable.errors() == 1);
    CHECK(variable.count("FE-MIXED-PORT") == 1);
}

TEST_CASE("Mixed: VHDL top instantiates a Verilog module with generics", "[vhdl][mixed]") {
    auto r = run({{"vsync.v", "module vlog_sync #(parameter WIDTH = 1, parameter MODE = \"FAST\") (\n"
                              "  input clk, input [WIDTH-1:0] d, output [WIDTH-1:0] q);\n"
                              "  reg [WIDTH-1:0] s1, s2;\n"
                              "  always @(posedge clk) begin s1 <= d; s2 <= s1; end\n"
                              "  assign q = (MODE == \"FAST\") ? s2 : s1;\n"
                              "endmodule\n"},
                  {"top.vhd", "library ieee; use ieee.std_logic_1164.all;\n"
                              "entity top is port (clk : in std_logic; d : in std_logic_vector(3 downto 0);\n"
                              "  q, r : out std_logic_vector(3 downto 0)); end;\n"
                              "architecture rtl of top is\n"
                              "  component vlog_sync is generic (width : natural; mode : string);\n"
                              "    port (clk : in std_logic; d : in std_logic_vector; q : out std_logic_vector);\n"
                              "  end component;\n"
                              "begin\n"
                              "  u0 : vlog_sync generic map (width => 4, mode => \"FAST\") port map (clk, d, q);\n"
                              "  u1 : entity work.vlog_sync generic map (WIDTH => 4, MODE => \"SLOW\")\n"
                              "    port map (clk => clk, d => d, q => r);\n"
                              "end;\n"}},
                 "top");
    REQUIRE(r.design);
    CHECK(r.errors() == 0);
    CHECK(r.design->instances.size() == 3);
    // two parameterizations (MODE "FAST" / "SLOW"): two bodies
    CHECK(std::ranges::count_if(r.design->bodies, [](const ir::ModuleBody& b) {
              return b.name == "vlog_sync" && b.params.starts_with("#(WIDTH=4, MODE=");
          }) == 2);
    CHECK(r.has("inst u0 : vlog_sync (.clk(clk), .d(d), .q(q))"));
    // the wrapper of the Verilog requests is not part of the design
    CHECK_FALSE(r.has("opencdc_mixed_wrapper"));
}

TEST_CASE("Mixed: VHDL top instantiates a Verilog library module", "[vhdl][mixed]") {
    test::TempDir dir;
    frontend::FrontendInput input;
    input.top = "top";
    input.sourceFiles = {dir.write("top.vhd", R"(
library ieee; use ieee.std_logic_1164.all;
entity top is port (clk, d : in std_logic; q : out std_logic); end;
architecture rtl of top is begin
  u : entity work.lib_register port map (clk => clk, d => d, q => q);
end;
)")};
    input.verilogLibraryFiles = {dir.write("library.v", R"(
module lib_register(input clk, d, output reg q);
    always @(posedge clk) q <= d;
endmodule
module spare; endmodule
)")};
    CollectingDiagnosticSink sink;
    const auto result = frontend::makeDefaultFrontend()->elaborate(input, sink);
    REQUIRE(result);
    REQUIRE(result.value().design);
    CHECK_FALSE(std::ranges::any_of(sink.diagnostics(), &Diagnostic::isError));
    const auto& tops = result.value().summary.topInstances;
    REQUIRE(tops.size() == 1);
    CHECK(tops.front().definition == "top");
    REQUIRE(tops.front().children.size() == 1);
    CHECK(tops.front().children.front().definition == "lib_register");
}

TEST_CASE("Mixed: search VHDL references again after crossing a Verilog boundary", "[vhdl][mixed]") {
    test::TempDir dir;
    frontend::FrontendInput input;
    input.top = "top";
    input.blackBoxUnknownModules = false;
    input.sourceFiles = {dir.write("top.vhd", R"(
library ieee; use ieee.std_logic_1164.all;
entity top is port (clk, d : in std_logic; q : out std_logic); end;
architecture rtl of top is begin
  u : entity work.UPPER port map (clk, d, q);
  inactive : if false generate
    unused : entity work.unused_cell port map (clk, d, q);
  end generate;
end;
library ieee; use ieee.std_logic_1164.all;
entity mid is port (clk, d : in std_logic; q : out std_logic); end;
architecture rtl of mid is begin
  u : entity work.leaf port map (clk, d, q);
end;
)")};
    const auto upper = dir.write("cells/Upper.sv", "module Upper(input clk,d, output q); mid u(clk,d,q); endmodule");
    dir.write("cells/unused_cell.sv", "invalid HDL in inactive generate");
    input.verilogLibrarySearch.directories = {upper.parent_path()};
    SECTION("discover a second library module in a later round") {
        const auto leaf = dir.write("cells/Leaf.v", R"(
module Leaf(input clk, d, output reg q);
    always @(posedge clk) q <= d;
endmodule
)");
        CollectingDiagnosticSink sink;
        const auto result = frontend::makeDefaultFrontend()->elaborate(input, sink);
        REQUIRE(result);
        for (const auto& d : sink.diagnostics())
            UNSCOPED_INFO(format(d));
        REQUIRE(result.value().design);
        CHECK(result.value().design->instances.size() == 4);
        CHECK(result.value().design->stats().registerBits == 1);
        CHECK(result.value().summary.searchedVerilogLibraryFiles ==
              std::vector{std::filesystem::canonical(upper), std::filesystem::canonical(leaf)});
        CHECK_FALSE(std::ranges::any_of(sink.diagnostics(), &Diagnostic::isError));
    }
    SECTION("honor the unresolved module policy after exhausting search") {
        CollectingDiagnosticSink sink;
        const auto result = frontend::makeDefaultFrontend()->elaborate(input, sink);
        REQUIRE(result);
        CHECK_FALSE(result.value().design);
        CHECK(std::ranges::count_if(sink.diagnostics(), [](const Diagnostic& d) {
            return d.code == "IR-UNRESOLVED-INSTANCE" && d.isError() && d.message.find("leaf") != std::string::npos;
        }) == 1);
    }
    // Only case-sensitive volumes can contain both spellings.
    if (!std::filesystem::exists(dir.path() / "cells/upper.sv")) {
        SECTION("reject conflicting filenames on case-sensitive volumes") {
            dir.write("cells/upper.sv", "module upper; endmodule");
            CollectingDiagnosticSink sink;
            const auto result = frontend::makeDefaultFrontend()->elaborate(input, sink);
            REQUIRE_FALSE(result);
            CHECK(result.error().code == "FE-LIBRARY-AMBIGUOUS");
        }
    }
}

TEST_CASE("Mixed: VHDL -> Verilog -> VHDL -> Verilog nesting converges", "[vhdl][mixed]") {
    auto r = run({{"leaf.v", "module leaf #(parameter N = 1) (input clk, input [N-1:0] d, output reg [N-1:0] q);\n"
                             "  always @(posedge clk) q <= d;\n"
                             "endmodule\n"},
                  {"mid.vhd", "library ieee; use ieee.std_logic_1164.all;\n"
                              "entity mid is generic (N : positive := 2);\n"
                              "  port (clk : in std_logic; d : in std_logic_vector(N-1 downto 0);\n"
                              "        q : out std_logic_vector(N-1 downto 0)); end;\n"
                              "architecture rtl of mid is begin\n"
                              "  u_leaf : entity work.leaf generic map (N => N) port map (clk => clk, d => d, q => q);\n"
                              "end;\n"},
                  {"upper.v", "module upper #(parameter N = 3) (input clk, input [N-1:0] d, output [N-1:0] q);\n"
                              "  mid #(.N(N)) u_mid (.clk(clk), .d(d), .q(q));\n"
                              "endmodule\n"},
                  {"top.vhd", "library ieee; use ieee.std_logic_1164.all;\n"
                              "entity top is port (clk : in std_logic; d : in std_logic_vector(4 downto 0);\n"
                              "  q : out std_logic_vector(4 downto 0)); end;\n"
                              "architecture rtl of top is begin\n"
                              "  u_up : entity work.upper generic map (N => 5) port map (clk, d, q);\n"
                              "end;\n"}},
                 "top");
    REQUIRE(r.design);
    CHECK(r.errors() == 0);
    CHECK(r.design->instances.size() == 4);
    CHECK(r.has("module leaf#(N=5)"));
    CHECK(r.has("reg q <= d @(posedge clk)"));
    CHECK(r.design->stats().registerBits == 5);
}

TEST_CASE("Mixed: top inferred across languages", "[vhdl][mixed]") {
    auto r = run({{"vsync.vhd", kVhdlSync},
                  {"top.v", "module top(input clk, input [1:0] d, output [1:0] q);\n"
                            "  vsync #(2) u (.clk(clk), .d(d), .q(q));\n"
                            "endmodule\n"}},
                 "");
    REQUIRE(r.design);
    REQUIRE(r.design->tops.size() == 1); // vsync is instantiated from Verilog: not a top
    CHECK(r.design->instance(r.design->tops.front()).hierPath == "top");
}

TEST_CASE("Mixed: narrower Verilog actual is zero-extended at a VHDL input", "[vhdl][mixed]") {
    auto r = run({{"vsync.vhd", kVhdlSync},
                  {"top.v", "module top(input clk, input [1:0] d, output [3:0] q);\n"
                            "  vsync #(.W(4)) u (.clk(clk), .d(d), .q(q));\n"
                            "endmodule\n"}},
                 "top");
    REQUIRE(r.design);
    CHECK(r.has(".d({2'b00, d})"));
}

TEST_CASE("Mixed: unknown Verilog modules honor the black-box option", "[vhdl][mixed]") {
    const std::vector<std::pair<std::string, std::string>> files{{"vsync.vhd", kVhdlSync},
                  {"top.v", "module top(input clk, input d, output q);\n"
                            "  nothing u (.a(d));\n"
                            "  vsync u2 (.clk(clk), .d(d), .q(q));\n"
                            "endmodule\n"}};
    const auto defaultPolicy = run(files, "top");
    CHECK(defaultPolicy.design);
    CHECK(defaultPolicy.errors() == 0);
    CHECK(defaultPolicy.count("FE-BLACKBOX-MODULE") == 1);
    const auto strict = run(files, "top", {}, false);
    CHECK_FALSE(strict.design);
    CHECK(strict.count("FE-UNKNOWN-MODULE") == 1);
}

TEST_CASE("Mixed negative: port that the VHDL entity does not have", "[vhdl][mixed]") {
    auto r = run({{"vsync.vhd", kVhdlSync},
                  {"top.v", "module top(input clk, input d, output q);\n"
                            "  vsync u (.clk(clk), .data(d), .q(q));\n"
                            "endmodule\n"}},
                 "top");
    CHECK_FALSE(r.design);
    CHECK(r.count("FE-MIXED-PORT") == 1);
}

TEST_CASE("Mixed negative: parameter value of the wrong kind for a VHDL generic", "[vhdl][mixed]") {
    auto r = run({{"vsync.vhd", kVhdlSync},
                  {"top.v", "module top(input clk, input d, output q);\n"
                            "  vsync #(.W(\"WIDE\")) u (.clk(clk), .d(d), .q(q));\n"
                            "endmodule\n"}},
                 "top");
    CHECK_FALSE(r.design);
    CHECK(r.count("VHDL-GENERIC") >= 1);
}

TEST_CASE("Mixed negative: name defined in both languages is reported", "[vhdl][mixed]") {
    auto r = run({{"vsync.vhd", kVhdlSync},
                  {"vsync.v", "module vsync #(parameter W = 1) (input clk, input [W-1:0] d, output [W-1:0] q);\n"
                              "  assign q = d;\nendmodule\n"},
                  {"top.v", "module top(input clk, input d, output q);\n"
                            "  vsync u (.clk(clk), .d(d), .q(q));\nendmodule\n"}},
                 "top");
    REQUIRE(r.design);
    CHECK(r.count("FE-MIXED-DUPLICATE") == 1);
    CHECK(r.design->stats().registers == 0); // the Verilog module is used
}

TEST_CASE("Mixed: only active VHDL foreign bindings require a unique spelling", "[vhdl][mixed]") {
    const std::string cells = R"(
module Cap(input clk, d, output reg q);
    always @(posedge clk) q <= d;
endmodule
module cap(input clk, d, output q);
    assign q = d;
endmodule
)";
    const std::string top = R"(
library ieee; use ieee.std_logic_1164.all;
entity top is port (clk, d : in std_logic; q : out std_logic); end;
architecture rtl of top is begin
    u : entity work.Cap port map (clk, d, q);
end;
)";
    SECTION("an exact textual match is still ambiguous in a VHDL direct instance") {
        const auto r = run({{"top.vhd", top}, {"cells.v", cells}}, "top");
        CHECK_FALSE(r.design);
        CHECK(r.count("FE-MIXED-AMBIGUOUS") == 1);
        CHECK(r.count("IR-UNRESOLVED-INSTANCE") == 0);
        const auto diagnostic = std::ranges::find(r.diags, "FE-MIXED-AMBIGUOUS", &Diagnostic::code);
        REQUIRE(diagnostic != r.diags.end());
        CHECK(diagnostic->location.file.ends_with("top.vhd"));
        CHECK(diagnostic->location.line == 5);
        CHECK(diagnostic->message.find("instance 'u'") != std::string::npos);
    }
    SECTION("a VHDL entity takes precedence over both Verilog definitions") {
        const auto r = run({{"top.vhd", top}, {"cells.v", cells}, {"local.vhd", R"(
library ieee; use ieee.std_logic_1164.all;
entity cap is port (clk, d : in std_logic; q : out std_logic); end;
architecture rtl of cap is begin q <= d; end;
)"}}, "top");
        REQUIRE(r.design);
        CHECK(r.count("FE-MIXED-AMBIGUOUS") == 0);
        CHECK(r.count("FE-MIXED-DUPLICATE") == 1);
        CHECK(r.design->stats().registers == 0);
    }
    SECTION("Verilog calls still bind case sensitively in a mixed project") {
        const auto r = run({{"top.vhd", top}, {"cells.v", cells}, {"root.v", R"(
module root(input clk, d, output q, r);
    Cap a(clk, d, q);
    cap b(clk, d, r);
endmodule
)"}}, "root");
        REQUIRE(r.design);
        CHECK(r.count("FE-MIXED-AMBIGUOUS") == 0);
        CHECK(r.design->stats().registers == 1);
        CHECK(r.design->instances.size() == 3);
    }
}

TEST_CASE("Mixed: a VHDL formal must select one Verilog port or packed field", "[vhdl][mixed]") {
    const auto bind = [](const std::string& ports, const std::string& connection,
                         const std::string& component = "") {
        const auto top = "library ieee; use ieee.std_logic_1164.all;\n"
                         "entity top is port (d : in std_logic; q : out std_logic); end;\n"
                         "architecture rtl of top is\n" + component + "\nbegin\n  u : " +
                         (component.empty() ? "entity work.cell_v" : "cell_v") +
                         " port map (" + connection + ");\nend;\n";
        return run({{"top.vhd", top}, {"cell.sv", "module cell_v(" + ports + "); endmodule\n"}},
                   "top", {}, true, frontend::LanguageStd::SystemVerilog2017);
    };
    const std::string ports = "input d, output Q, q";
    const std::string component = "component cell_v is port (d : in std_logic; q : out std_logic); end component;";
    SECTION("a positional component connection still uses the component formal name") {
        auto r = bind(ports, "d, q", component);
        CHECK_FALSE(r.design);
        CHECK(r.count("FE-MIXED-AMBIGUOUS") == 1);
    }
    SECTION("direct positional connections do not require a name lookup") {
        auto r = bind(ports, "d, open, q");
        REQUIRE(r.design);
        CHECK(r.errors() == 0);
    }
    SECTION("an omitted component default cannot drive two inputs") {
        auto r = bind("input d, en, EN, output q", "d => d, q => q",
                      "component cell_v is port (d : in std_logic; en : in std_logic := '1'; "
                      "q : out std_logic); end component;");
        CHECK_FALSE(r.design);
        CHECK(r.count("FE-MIXED-AMBIGUOUS") == 1);
    }
    SECTION("a selected packed member must be unique in its own record") {
        auto r = bind("input d, output struct packed {logic Q; logic q;} data", "d => d, data.q => q");
        CHECK_FALSE(r.design);
        CHECK(r.count("FE-MIXED-AMBIGUOUS") == 1);
        const auto diag = std::ranges::find(r.diags, "FE-MIXED-AMBIGUOUS", &Diagnostic::code);
        REQUIRE(diag != r.diags.end());
        CHECK(diag->message.find("multiple fields") != std::string::npos);
        REQUIRE(diag->notes.size() == 2);
        CHECK(diag->notes[0] != diag->notes[1]);
    }
    SECTION("a unique member binds even if other members differ only in case") {
        auto r = bind("input d, output struct packed {logic Q; logic q; logic Other;} data",
                      "d => d, data.other => q");
        REQUIRE(r.design);
        CHECK(r.errors() == 0);
    }
}

TEST_CASE("Mixed: positional Verilog parameters keep case-sensitive identities", "[vhdl][mixed]") {
    const std::string module = R"(
module cell_v #(parameter P=0, p=0)(input clk,d,output q);
    reg meta,sync;
    always @(posedge clk) begin meta<=d; sync<=meta; end
    assign q = P ? meta : sync;
endmodule
)";
    const auto bind = [&](const std::string& map) {
        return run({{"cell.v", module}, {"top.vhd",
            "library ieee; use ieee.std_logic_1164.all;\n"
            "entity top is port(clk,d:in std_logic; q:out std_logic); end;\n"
            "architecture rtl of top is begin\n"
            "u: entity work.cell_v generic map("+map+") port map(clk,d,q); end;\n"}}, "top");
    };
    SECTION("positions and open use the declared parameter order") {
        for (const auto* map : {"1, 0", "0, 1", "1, open", "open, 1"}) {
            const auto r = bind(map);
            REQUIRE(r.design);
            CHECK(r.errors() == 0);
        }
    }
    SECTION("named associations remain ambiguous including open") {
        for (const auto* map : {"P => 1", "p => open"}) {
            const auto r = bind(map);
            CHECK_FALSE(r.design);
            CHECK(r.count("VHDL-GENERIC-MAP") == 1);
        }
    }
    SECTION("different case-sensitive overrides cannot share an elaboration request") {
        const auto r = run({{"cell.v", module}, {"top.vhd", R"(
library ieee; use ieee.std_logic_1164.all;
entity top is port(clk,d:in std_logic; q,r:out std_logic); end;
architecture rtl of top is begin
u: entity work.cell_v generic map(1,open) port map(clk,d,q);
v: entity work.cell_v generic map(open,1) port map(clk,d,r);
end;
)"}}, "top");
        REQUIRE(r.design);
        CHECK(r.errors() == 0);
        CHECK(std::ranges::count(r.design->bodies, "cell_v", &ir::ModuleBody::name) == 2);
    }
    SECTION("a positional open reserves the same parameter as a later named association") {
        const auto r = run({{"cell.v","module cell_v #(parameter WIDTH=1)(output q); assign q=WIDTH; endmodule"},
            {"top.vhd",R"(
library ieee; use ieee.std_logic_1164.all;
entity top is port(q:out std_logic); end;
architecture rtl of top is begin
u: entity work.cell_v generic map(open,WIDTH=>2) port map(q);
end;
)"}}, "top");
        CHECK_FALSE(r.design);
        CHECK(r.count("VHDL-GENERIC-MAP") == 1);
    }
}

TEST_CASE("Mixed: a top that names nothing suggests the closest units", "[vhdl][mixed]") {
    // Digilent's MIPI_CSI2_RxTop.vhd declares 'mipi_csi2_rx_top'
    auto r = run({{"vsync.vhd", kVhdlSync},
                  {"top.vhd", "library ieee; use ieee.std_logic_1164.all;\n"
                              "entity mipi_csi2_rx_top is port (clk : in std_logic; d : in std_logic_vector(0 downto 0);\n"
                              "  q : out std_logic_vector(0 downto 0)); end;\n"
                              "architecture rtl of mipi_csi2_rx_top is begin\n"
                              "  u : entity work.vsync port map (clk => clk, d => d, q => q);\n"
                              "end;\n"},
                  {"m.v", "module other(input a, output b); assign b = a; endmodule\n"}},
                 "MIPI_CSI2_RxTop");
    CHECK_FALSE(r.design);
    const auto it = std::ranges::find(r.diags, std::string("FE-SLANG-InvalidTopModule"), &Diagnostic::code);
    REQUIRE(it != r.diags.end());
    CHECK(it->message.find("neither a VHDL entity nor a Verilog module") != std::string::npos);
    REQUIRE_FALSE(it->notes.empty());
    CHECK(it->notes.front().find("'mipi_csi2_rx_top'") != std::string::npos);
    // negative: an unrelated name gets no suggestion
    auto far = run({{"vsync.vhd", kVhdlSync}, {"m.v", "module other(input a, output b); assign b = a; endmodule\n"}},
                   "completely_different_name");
    const auto f = std::ranges::find(far.diags, std::string("FE-SLANG-InvalidTopModule"), &Diagnostic::code);
    REQUIRE(f != far.diags.end());
    CHECK(f->notes.empty());
}

TEST_CASE("Mixed: vendor library clause after a comment that says 'library'", "[vhdl][mixed]") {
    // Digilent: "-- Uncomment the following library declaration if instantiating\n-- any Xilinx primitives ..."
    auto r = run({{"t.vhd", "library ieee; use ieee.std_logic_1164.all;\n"
                            "-- Uncomment the following library declaration if instantiating\n"
                            "-- any Xilinx primitives in this code.\n"
                            "library UNISIM;\nuse UNISIM.VComponents.all;\n"
                            "entity t is port (i : in std_logic; o : out std_logic); end;\n"
                            "architecture rtl of t is begin\n"
                            "  b : BUFG port map (I => i, O => o);\n"
                            "end;\n"}},
                 "t");
    REQUIRE(r.design);
    CHECK(r.errors() == 0);
    CHECK(r.count("VHDL-UNDECLARED") == 0);
}

TEST_CASE("Mixed: outputs of a declared component without an entity are black-box outputs", "[vhdl][mixed]") {
    // Digilent Ram2Ddr: the MIG 'ddr' component drives ui_clk; rstn feeds its sys_rst
    auto r = run({{"t.vhd", "library ieee; use ieee.std_logic_1164.all;\n"
                            "entity t is port (clk, rst, d : in std_logic; q : out std_logic); end;\n"
                            "architecture rtl of t is\n"
                            "  component ddr port (sys_clk_i, sys_rst : in std_logic; ui_clk : out std_logic;\n"
                            "    app_rdy : out std_logic); end component;\n"
                            "  signal rstn, ui_clk, rdy, r1 : std_logic;\n"
                            "begin\n"
                            "  process (clk) begin if rising_edge(clk) then rstn <= not rst; end if; end process;\n"
                            "  u : ddr port map (sys_clk_i => clk, sys_rst => rstn, ui_clk => ui_clk, app_rdy => rdy);\n"
                            "  process (ui_clk) begin if rising_edge(ui_clk) then r1 <= rdy and d; end if; end process;\n"
                            "  q <= r1;\n"
                            "end;\n"}},
                 "t");
    REQUIRE(r.design);
    CHECK(r.count("IR-UNRESOLVED-INSTANCE") == 1);
    // rstn is read by the black box: kept; r1 is clocked by the black box's ui_clk
    CHECK(r.has("reg rstn"));
    CHECK(r.has("reg r1"));
    const auto& top = r.design->body(r.design->instance(r.design->tops.front()).body);
    const auto it = std::ranges::find(top.children, std::string("u"), &ir::ChildInstance::name);
    REQUIRE(it != top.children.end());
    CHECK(std::ranges::count_if(it->ports, [](const ir::PortBinding& p) { return p.dir == ir::PortDir::Out; }) == 2);
    CHECK(std::ranges::count_if(it->ports, [](const ir::PortBinding& p) { return p.dir == ir::PortDir::In; }) == 2);
}
