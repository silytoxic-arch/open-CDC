#include "constraints/Lpf.h"
#include "constraints/Sdc.h"
#include "core/PathUtil.h"

#include "../DesignUtil.h"
#include "../TestUtil.h"

#include <catch2/catch_test_macros.hpp>

#include <sstream>

using namespace opencdc;
using namespace opencdc::constraints;

namespace {

/// Resolver with a fixed list of names (no design): records queries.
class FakeResolver final : public IObjectResolver {
public:
    std::vector<std::string> portNames{"clk", "clk_b", "rst_n", "data[0]", "data[1]"};
    std::vector<Object> netObjects;
    std::vector<std::string> queries;

    std::vector<Object> ports(std::string_view p, bool nocase) override {
        queries.push_back("ports:" + std::string(p));
        std::vector<Object> out;
        for (std::size_t i = 0; i < portNames.size(); ++i) // each port its own bit
            if (globMatch(p, portNames[i], nocase)) {
                auto& port = out.emplace_back(Object{ObjectKind::Port, portNames[i],
                    {graph::BitRef{ir::InstanceId{0}, ir::NetId{static_cast<std::uint32_t>(i)}, 0}}});
                port.direction = ir::PortDir::InOut;
            }
        return out;
    }
    std::vector<Object> pins(std::string_view p, bool, bool) override {
        queries.push_back("pins:" + std::string(p));
        return {};
    }
    std::vector<Object> nets(std::string_view p, bool hier, bool nocase) override {
        queries.push_back(std::string(hier ? "hnets:" : "nets:") + std::string(p));
        std::vector<Object> out;
        std::ranges::copy_if(netObjects, std::back_inserter(out),
                             [&](const Object& net) { return globMatch(p, net.name, nocase); });
        return out;
    }
};

struct Parsed {
    ConstraintSet set;
    std::vector<Diagnostic> diags;
    [[nodiscard]] std::size_t countCode(std::string_view c) const {
        return static_cast<std::size_t>(std::ranges::count_if(diags, [&](const Diagnostic& d) { return d.code == c; }));
    }
};

Parsed parse(std::string_view text, IObjectResolver& r, const std::filesystem::path& fileName = "t.sdc") {
    Parsed p;
    CollectingDiagnosticSink sink;
    parseSdc(text, toUtf8(fileName), r, p.set, sink);
    p.diags = sink.take();
    for (const auto& d : p.diags)
        UNSCOPED_INFO(format(d));
    return p;
}

void checkNamedClockQuery(const ClockQueryRef& query, std::string_view name) {
    REQUIRE(query);
    REQUIRE(query->candidates.size() == 1);
    const auto& candidate = query->candidates.front();
    CHECK(candidate.kind == ObjectKind::Clock);
    CHECK(candidate.name == name);
    CHECK(candidate.clockDeclarationLimit == 0);
}

} // namespace

TEST_CASE("Glob matching", "[constraints]") {
    CHECK(globMatch("clk*", "clk_a"));
    CHECK(globMatch("*", ""));
    CHECK(globMatch("c?k", "clk"));
    CHECK_FALSE(globMatch("clk", "clk_a"));
    CHECK(globMatch("u_*/q_reg", "u_rx/q_reg"));
    CHECK(globMatch("data\\[0\\]", "data[0]"));
    CHECK(globMatch("CLK", "clk", true));
    CHECK_FALSE(globMatch("CLK", "clk", false));
    CHECK(globMatch("*_reg*", "a_reg[3]"));
}

TEST_CASE("Tcl syntax: braces, quotes, continuation, comments, variables, nesting", "[constraints]") {
    FakeResolver r;
    auto p = parse("# comment line\n"
                   "set P 4.0 ; set name \"clk_main\"\n"
                   "create_clock -period $P -name ${name} \\\n"
                   "    -waveform {0 2.0} [get_ports {clk}]\n"
                   "create_clock -name vclk -period 10   ;# virtual clock\n"
                   "create_clock -period 8 [get_ports [list clk_b]]\n",
                   r);
    CHECK(p.countCode("CON-PARSE") == 0);
    REQUIRE(p.set.clocks.size() == 3);
    const auto& c = p.set.clocks[0];
    CHECK(c.name == "clk_main");
    CHECK(c.periodNs == 4.0);
    CHECK(c.waveform == std::vector<double>{0.0, 2.0});
    CHECK(c.sources.size() == 1);
    CHECK(c.loc.line == 3);
    CHECK(p.set.clocks[1].name == "vclk");
    CHECK(p.set.clocks[1].sources.empty());
    CHECK(p.set.clocks[2].name == "clk_b"); // default name = object name
}

TEST_CASE("Tcl: a backslash-newline inside braces or quotes is one space", "[constraints]") {
    // SNES_MiSTer SNES.sdc lists register names inside braces over several lines,
    // each ending in a backslash
    FakeResolver r;
    auto p = parse("set_false_path -from [get_ports { clk \\\n"
                   "\t\t\t\t   clk_b }] \\\n"
                   "  -to [get_ports \"data\\[0\\] \\\n    data\\[1\\]\"]\n"
                   // negative: an escaped character that is not a newline stays part of the name
                   "set_false_path -from [get_ports {data\\[0\\]}]\n"
                   "create_clock -period 4 -name late [get_ports rst_n]\n",
                   r);
    CHECK(p.countCode("CON-PARSE") == 0);
    CHECK(p.countCode("CON-UNMATCHED") == 0);
    CHECK(std::ranges::find(r.queries, "ports:\\") == r.queries.end());
    CHECK(std::ranges::find(r.queries, "ports:clk") != r.queries.end());
    CHECK(std::ranges::find(r.queries, "ports:clk_b") != r.queries.end());
    CHECK(std::ranges::find(r.queries, "ports:data[1]") != r.queries.end()); // quotes substitute \\[
    CHECK(std::ranges::find(r.queries, "ports:data\\[0\\]") != r.queries.end()); // braces keep it
    REQUIRE(p.set.pathExceptions.size() == 2);
    CHECK(p.set.pathExceptions[0].from.size() == 2);
    CHECK(p.set.pathExceptions[0].to.size() == 2);
    CHECK(p.set.pathExceptions[1].from.size() == 1);
    // line numbers still count the continued lines
    REQUIRE(p.set.clocks.size() == 1);
    CHECK(p.set.clocks[0].loc.line == 6);
}

TEST_CASE("CRLF line endings (files written on Windows) parse like LF", "[constraints]") {
    const std::string lf = "# comment \\\n"
                           "  continued comment\n"
                           "create_clock -period 4 -name a [get_ports clk]\n"
                           "create_clock -period 5 -name b [get_ports clk_b]\n"
                           "set_clock_groups -asynchronous \\\n"
                           "    -group [get_clocks a] \\\n"
                           "    -group [get_clocks b]\n"
                           "create_clock -period 6 -name c [get_ports rst_n]\n";
    std::string crlf;
    for (const char ch : lf)
        crlf += ch == '\n' ? std::string("\r\n") : std::string(1, ch);
    for (const std::string* text : {&lf, static_cast<const std::string*>(&crlf)}) {
        FakeResolver r;
        auto p = parse(*text, r);
        CHECK(p.countCode("CON-PARSE") == 0);
        CHECK(p.diags.empty());
        REQUIRE(p.set.clocks.size() == 3);
        REQUIRE(p.set.groups.size() == 1);
        const auto& group = p.set.groups.front();
        REQUIRE(group.groups.size() == 2);
        REQUIRE(group.memberQueries.size() == 2);
        for (std::size_t i = 0; i < group.memberQueries.size(); ++i) {
            REQUIRE(group.memberQueries[i].size() == 1);
            const auto& candidates = group.memberQueries[i][0]->candidates;
            REQUIRE(candidates.size() == 1);
            REQUIRE(candidates[0].clockMembers);
            REQUIRE(candidates[0].clockMembers->size() == 1);
            const auto& member = candidates[0].clockMembers->front();
            CHECK(member.name == (i == 0 ? "a" : "b"));
            CHECK(member.declarationId != 0);
            CHECK(member.declarationId == p.set.clocks[i].declarationId);
        }
        CHECK(p.set.clocks[2].name == "c");
        CHECK(p.set.clocks[2].loc.line == 8); // line numbers are unchanged
    }
}

TEST_CASE("Bus bit selects are not command substitutions", "[constraints]") {
    FakeResolver r;
    auto p = parse("create_clock -period 5 [get_ports data[0]]\n"
                   "create_clock -period 5 -name b1 [get_ports {data[1]}]\n",
                   r);
    REQUIRE(p.set.clocks.size() == 2);
    CHECK(p.set.clocks[0].name == "data[0]");
    CHECK(p.set.clocks[1].sources.size() == 1);
}

TEST_CASE("Clock groups with get_clocks and plain lists", "[constraints]") {
    FakeResolver r;
    auto p = parse("set_clock_groups -asynchronous -group [get_clocks {a b}] -group {c}\n"
                   "set_clock_groups -name ex -physically_exclusive -group a -group [get_clocks d*]\n",
                   r);
    REQUIRE(p.set.groups.size() == 2);
    CHECK(p.set.groups[0].kind == GroupKind::Asynchronous);
    CHECK(p.set.groups[0].groups == std::vector<std::vector<std::string>>{{}, {"c"}});
    const auto& asynchronous = p.set.groups[0].memberQueries;
    REQUIRE(asynchronous.size() == 1);
    REQUIRE(asynchronous[0].size() == 2);
    checkNamedClockQuery(asynchronous[0][0], "a");
    checkNamedClockQuery(asynchronous[0][1], "b");
    CHECK(p.set.groups[1].kind == GroupKind::PhysicallyExclusive);
    CHECK(p.set.groups[1].name == "ex");
    CHECK(p.set.groups[1].groups == std::vector<std::vector<std::string>>{{"a"}, {}});
    const auto& exclusive = p.set.groups[1].memberQueries;
    REQUIRE(exclusive.size() == 2);
    CHECK(exclusive[0].empty());
    REQUIRE(exclusive[1].size() == 1);
    checkNamedClockQuery(exclusive[1].front(), "d*");
}

TEST_CASE("Detached clock group options do not apply a partial declaration", "[constraints]") {
    FakeResolver r;
    auto broken = parse("set_clock_groups -asynchronous -group [get_clocks a]\r\n"
                        "  -group [create_clock -name skipped -period 8]\r\n"
                        "  -group\\\r\n"
                        "    {c}; create_clock -name retained -period 10\r\n", r);
    CHECK(broken.set.groups.empty());
    REQUIRE(broken.set.clocks.size() == 1);
    CHECK(broken.set.clocks.front().name == "retained");
    REQUIRE(broken.diags.size() == 1);
    CHECK(broken.diags.front().code == "CON-CLOCK-GROUP-CONTINUATION");
    CHECK(broken.diags.front().severity == Severity::Warning);
    CHECK(broken.diags.front().location.line == 1);

    auto continued = parse("set_clock_groups -asynchronous -group a \\\r\n"
                           "  -group {b}\r\n", r);
    REQUIRE(continued.set.groups.size() == 1);
    CHECK(continued.set.groups.front().groups == std::vector<std::vector<std::string>>{{"a"}, {"b"}});
    CHECK(continued.diags.empty());

    auto separated = parse("set_clock_groups -asynchronous -group a;\n"
                           "-group b\n"
                           "set_clock_groups -asynchronous -group c\n"
                           "# a separate command below\n"
                           "-group d\n", r);
    CHECK(separated.set.groups.size() == 2);
    CHECK(separated.countCode("CON-CLOCK-GROUP-CONTINUATION") == 0);
    CHECK(separated.countCode("CON-UNKNOWN-COMMAND") == 2);

    auto procedure = parse("proc -group {name} {create_clock -name $name -period 10}\n"
                           "set_clock_groups -asynchronous -group a\n"
                           "-group retained\n", r);
    CHECK(procedure.diags.empty());
    CHECK(procedure.set.groups.size() == 1);
    REQUIRE(procedure.set.clocks.size() == 1);
    CHECK(procedure.set.clocks.front().name == "retained");
}

TEST_CASE("Generated clocks", "[constraints]") {
    FakeResolver r;
    auto p = parse("create_generated_clock -name div2 -source [get_ports clk] -divide_by 2 [get_ports clk_b]\n"
                   "create_generated_clock -name g2 -master_clock [get_clocks clk] -multiply_by 3 -invert [get_ports "
                   "rst_n]\n",
                   r);
    REQUIRE(p.set.clocks.size() == 2);
    CHECK(p.set.clocks[0].generated);
    CHECK(p.set.clocks[0].divideBy == 2);
    CHECK(p.set.clocks[0].masterSource.size() == 1);
    REQUIRE(p.set.clocks[1].masterClocks.size() == 1);
    CHECK(p.set.clocks[1].masterClocks.front().name == "clk");
    CHECK(p.set.clocks[1].multiplyBy == 3);
    CHECK(p.set.clocks[1].invert);
}

TEST_CASE("Primary clock declarations are applied only with complete timing", "[constraints]") {
    FakeResolver r;
    auto p = parse(R"(
        create_clock -name kept -period 10 -waveform {8 9 0 3} [get_ports clk]
        create_clock -name kept -period 4 -quiet -waveform {0 typo 2} [get_ports clk]
        create_clock -name explicit_wrap -period 10 -verbose -waveform {8 12} [get_ports clk_b]
        create_clock -name empty -period 10 -waveform {}
        create_clock -name odd -period 10 -waveform {0 2 4}
        create_clock -name unordered -period 10 -waveform {1 6 2 7}
        create_clock -name repeated_edge -period 10 -waveform {2 2}
        create_clock -name one_period -period 10 -waveform {2 12}
        create_clock -name late_rise -period 10 -waveform {11 13}
        create_clock -name nonfinite -period 10 -waveform {2 Inf}
        create_clock -name negative -period 10 -waveform {2 -1}
        create_clock -name duplicate -period 10 -waveform {0 5} -waveform {0 2}
        create_clock -name nonfinite_period -period NaN
        create_clock -name missing_period
        create_clock -name duplicate_period -period 4 -period 10
        create_clock -name unknown_option -period 10 -unsupported_option
    )", r);
    REQUIRE(p.set.clocks.size() == 2);
    CHECK(p.set.clocks[0].name == "kept");
    CHECK(p.set.clocks[0].periodNs == 10);
    CHECK(p.set.clocks[0].waveform == std::vector<double>{8, 9, 0, 3});
    CHECK(p.set.clocks[1].waveform == std::vector<double>{8, 12});
    CHECK(p.countCode("CON-PARSE") == 13);
    CHECK(p.countCode("CON-UNKNOWN-OPTION") == 1);
    CHECK(p.countCode("CON-DUPLICATE-CLOCK") == 0);
}

TEST_CASE("Clock groups reject malformed arguments without applying a partial group", "[constraints]") {
    FakeResolver r;
    auto p = parse("set_clock_groups -asynchronous -mystery -group a -group b\n"
                   "set_clock_groups -asynchronous -group a -group\n"
                   "set_clock_groups -asynchronous -group a -group -name incomplete\n"
                   "set_clock_groups -asynchronous -group [get_ports clk] -group b\n"
                   "set_clock_groups -asynchronous -group a -group b stray\n"
                   "set_clock_groups -asynchronous -quiet -verbose -name valid -group a -group b\n",
                   r);
    REQUIRE(p.set.groups.size() == 1);
    CHECK(p.set.groups.front().name == "valid");
    CHECK(p.set.groups.front().groups == std::vector<std::vector<std::string>>{{"a"}, {"b"}});
    CHECK(p.countCode("CON-UNKNOWN-OPTION") == 1);
    CHECK(p.countCode("CON-PARSE") == 4);
    CHECK(p.countCode("CON-CLOCK-GROUP-ARGS") == 3);
}

TEST_CASE("Timing exceptions require valid options and operands", "[constraints]") {
    FakeResolver r;
    auto p = parse("set_false_path -from [get_clocks a] -to [get_clocks b] stray\n"
                   "set_max_delay -datapath_only -from [get_clocks a] -to [get_clocks b]\n"
                   "set_false_path -quiet -unsupported -to [get_ports clk]\n"
                   "set bad_ports [get_ports -bogus clk]\n"
                   "set_false_path -to $bad_ports\n"
                   "set_false_path -from -to [get_ports clk]\n"
                   "set_max_delay -datapath_only -verbose 5e-1 -from [get_clocks a] -to [get_clocks b]\n"
                   "set_false_path -to [get_ports clk]\n",
                   r);
    REQUIRE(p.set.clockExceptions.size() == 1);
    CHECK(p.set.clockExceptions.front().loc.line == 7);
    REQUIRE(p.set.pathExceptions.size() == 1);
    CHECK(p.set.pathExceptions.front().loc.line == 8);
    CHECK(p.countCode("CON-PARSE") == 3);
    CHECK(p.countCode("CON-UNKNOWN-OPTION") == 2);
}

TEST_CASE("Clock-derived delay expressions retain their timing-exception endpoints", "[constraints]") {
    FakeResolver r;
    auto p = parse("set period [get_property PERIOD [get_clocks -of_objects [get_ports clk]]]\n"
                   "set_max_delay -datapath_only $period -to [get_ports clk]\n"
                   "set_max_delay -datapath_only [expr $period/4] -to [get_ports clk]\n"
                   "set_max_delay -datapath_only [expr {min($period, 2.0)}] -to [get_ports clk]\n"
                   "set bad NaN\n"
                   "set_max_delay -datapath_only $bad -to [get_ports clk]\n"
                   "set_max_delay -datapath_only [expr {NaN + 1}] -to [get_ports clk]\n",
                   r);
    REQUIRE(p.set.pathExceptions.size() == 3);
    CHECK(p.set.pathExceptions[0].loc.line == 2);
    CHECK(p.set.pathExceptions[1].loc.line == 3);
    CHECK(p.set.pathExceptions[2].loc.line == 4);
    CHECK(p.countCode("CON-PARSE") == 2);
}

TEST_CASE("Tcl control flow requires a resolved clock period", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"(
set period [get_property PERIOD [get_clocks -of_objects [get_ports clk]]]
set calculated [expr {round($period / 2)}]
set compared [expr {$period >= 10}]
if {$period <= 10} { create_clock -name bad_le -period 1 } else { create_clock -name bad_else -period 1 }
if "$period >= 10" { create_clock -name bad_quoted -period 1 }
if {[expr $period != 10]} { create_clock -name bad_inlined -period 1 }
if {$period eq "nan"} { create_clock -name bad_string -period 1 }
if {$compared} { create_clock -name bad_variable -period 1 }
if {!$calculated} { create_clock -name bad_not -period 1 }
if {$period && [create_clock -name bad_rhs -period 1]} { create_clock -name bad_and -period 1 }
if {$period ? [create_clock -name bad_then -period 1] : [create_clock -name bad_alt -period 1]} { puts bad }
if {1 && $period} { puts bad }
if {0 || $period} { puts bad }
while {$period <= 10} { create_clock -name bad_while -period 1; break }
for {set i 0} {$period} {incr i} { create_clock -name bad_for -period 1; break }
if {0} { puts bad } elseif {$period > 1} { puts bad } else { create_clock -name bad_elseif -period 1 }
if {1 || [create_clock -name bad_short_or -period 1]} { create_clock -name known_or -period 10 }
if {0 && [create_clock -name bad_short_and -period 1]} { puts bad } else { create_clock -name known_and -period 10 }
set selected [expr {1 ? 13 : [create_clock -name bad_unselected -period 1]}]
if {1 || $absent} { create_clock -name known_branch -period $selected }
if {NaN <= 10} { create_clock -name bad_literal -period 1 }
set_max_delay -datapath_only [expr {$period > 10 ? 3 : 5}] -to [get_ports clk]
)", r);
    REQUIRE(p.set.clocks.size() == 3);
    CHECK(p.set.clocks[0].name == "known_or");
    CHECK(p.set.clocks[1].name == "known_and");
    CHECK(p.set.clocks[2].name == "known_branch");
    CHECK(p.set.clocks[2].periodNs == 13.0);
    CHECK(p.countCode("CON-TCL-DEFERRED-CONDITION") == 13);
    CHECK(p.countCode("CON-PARSE") == 0);
    CHECK(p.set.pathExceptions.size() == 1);
}

TEST_CASE("Tcl composed text and list elements retain unresolved clock periods", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"(
set period [get_property PERIOD [get_clocks -of_objects [get_ports clk]]]
set inner [list 13 $period]
set nested [list $inner 20]
set selected [lindex [lindex $nested 0] end]
if {$selected != 10} { create_clock -name bad_nested -period 1 }
if {[lindex $inner 0] == 13 && [llength $nested] == 2} { create_clock -name known_item -period 13 }
set extended [concat [list 3] $inner]
if {[lindex $extended end] != 10} { create_clock -name bad_concat -period 1 }
lappend targets 9 $period
foreach {known pending} $targets {
    if {$known == 9} { create_clock -name known_foreach -period 9 }
    if {$pending != 10} { create_clock -name bad_foreach -period 1 }
}
proc last_arg {args} { return [lindex $args end] }
if {[last_arg 13 $period] != 10} { create_clock -name bad_proc -period 1 }
set label "period=$period"
if {$label eq "period=nan"} { create_clock -name bad_text -period 1 }
if "\"$label\" eq \"period=nan\"" { create_clock -name bad_substituted -period 1 }
set comparison "$period <= 10"
if $comparison { create_clock -name bad_expression -period 1 }
set command "\[expr {$period != 10}\]"
if $command { create_clock -name bad_command -period 1 }
if {[lindex $targets $period] eq ""} { create_clock -name bad_index -period 1 }
set steps 0
incr steps $period
if {$steps == 0} { create_clock -name bad_counter -period 1 }
set body "if {$period != 10} { create_clock -name bad_body -period 1 }"
if {1} $body
proc hidden {} $body
set_max_delay [lindex $targets end] -datapath_only -to [get_ports clk]
)", r);
    REQUIRE(p.set.clocks.size() == 2);
    CHECK(p.set.clocks[0].name == "known_item");
    CHECK(p.set.clocks[1].name == "known_foreach");
    CHECK(p.countCode("CON-TCL-DEFERRED-CONDITION") == 10);
    CHECK(p.countCode("CON-TCL-DEFERRED-VALUE") == 4);
    CHECK(p.countCode("CON-PARSE") == 0);
    CHECK(p.set.pathExceptions.size() == 1);
}

TEST_CASE("Tcl integer counters and list indices reject invalid conversions", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"(
set n 9223372036854775807
incr n 1
incr n -9223372036854775808
incr n NaN
if {$n == -1} { create_clock -name valid_counter -period 1 }
set values [list 12 13 14]
create_clock -name valid_index -period [lindex $values end-1]
lindex $values Inf
lindex $values end-9223372036854775808
)", r);
    REQUIRE(p.set.clocks.size() == 2);
    CHECK(p.set.clocks[0].name == "valid_counter");
    CHECK(p.set.clocks[1].periodNs == 13.0);
    CHECK(p.countCode("CON-PARSE") == 4);
}

TEST_CASE("Unresolved Tcl operands cannot select constraint targets", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"(
set period [get_property PERIOD [get_clocks -of_objects [get_ports clk]]]
set name "B_$period"
set clocks [get_clocks -quiet $name]
if {$clocks eq ""} { create_clock -name guessed -period 1 }
set_false_path -quiet -from [get_clocks A] -to $clocks
set_input_delay -clock $name 1 [get_ports clk]
set_input_delay -clock A 1 [get_ports -quiet $name]
source "${name}.sdc"
current_instance -quiet $name
set_max_delay -datapath_only $period -from [get_clocks A] -to [get_clocks B_nan]
set_max_delay -datapath_only $period -to [get_ports clk]
set_input_delay -clock A $period [get_ports clk]
set_clock_groups -logically_exclusive -name $name -group A -group B_nan
)", r);
    CHECK(p.countCode("CON-TCL-DEFERRED-OPERAND") == 7);
    CHECK(std::ranges::all_of(p.diags, [](const Diagnostic& d) {
        return d.code != "CON-TCL-DEFERRED-OPERAND" || d.severity == Severity::Warning;
    }));
    CHECK(p.countCode("CON-TCL-DEFERRED-CONDITION") == 1);
    CHECK(p.countCode("CON-UNMATCHED") == 0);
    CHECK(p.countCode("CON-OPEN") == 0);
    CHECK(p.set.clocks.empty());
    REQUIRE(p.set.clockExceptions.size() == 1);
    REQUIRE(p.set.clockExceptions[0].toQueries.size() == 1);
    checkNamedClockQuery(p.set.clockExceptions[0].toQueries.front(), "B_nan");
    CHECK(p.set.pathExceptions.size() == 1);
    CHECK(p.set.inputDelays.size() == 1);
    CHECK(p.set.groups.size() == 1);
}

TEST_CASE("Timing-exception qualifiers cannot become unconditional endpoints", "[constraints]") {
    FakeResolver r;
    auto p = parse("set_false_path -th [get_ports clk] -to [get_ports clk]\n"
                   "set_false_path -se -fro [get_clocks a] -to [get_clocks b]\n"
                   "set_false_path -q -ho -from [get_clocks a] -to [get_clocks b]\n"
                   "set_false_path -fall_th [get_ports missing] -from [get_clocks a] -to [get_clocks b]\n"
                   "set_false_path -rise_t [get_ports clk] -to [get_ports clk]\n"
                   "set_max_delay -data 2.5 -res -from [get_clocks a] -to [get_clocks b]\n"
                   "set_false_path -setup -hold -fro [get_clocks a] -to [get_clocks b]\n"
                   "set_false_path -comment {-hold} -to [get_ports clk]\n"
                   "set_false_path -fall_from [get_clocks a] -rise_to [get_clocks b] -hold\n"
                   "set_false_path -rise_from [get_ports clk] -to [get_clocks b]\n"
                   "set_false_path -fall_from [get_clocks a] -from [get_clocks a] -to [get_clocks b]\n",
                   r);
    REQUIRE(p.set.clockExceptions.size() == 1);
    const auto& clockException = p.set.clockExceptions.front();
    CHECK(clockException.loc.line == 7);
    REQUIRE(clockException.fromQueries.size() == 1);
    REQUIRE(clockException.toQueries.size() == 1);
    checkNamedClockQuery(clockException.fromQueries.front(), "a");
    checkNamedClockQuery(clockException.toQueries.front(), "b");
    REQUIRE(p.set.pathExceptions.size() == 4);
    CHECK(p.set.pathExceptions[0].scope.checks == FalsePathScope::Setup);
    CHECK(p.set.pathExceptions[1].scope.checks == FalsePathScope::Hold);
    CHECK(p.set.pathExceptions[2].loc.line == 8);
    CHECK_FALSE(p.set.pathExceptions[2].scope.isRestricted());
    const auto& edge = p.set.pathExceptions[3];
    CHECK(edge.scope.fromEdge == ir::Edge::Neg);
    CHECK(edge.scope.toEdge == ir::Edge::Pos);
    CHECK(edge.scope.checks == FalsePathScope::Hold);
    REQUIRE(edge.fromClockQueries.size() == 1);
    REQUIRE(edge.toClockQueries.size() == 1);
    checkNamedClockQuery(edge.fromClockQueries.front(), "a");
    checkNamedClockQuery(edge.toClockQueries.front(), "b");
    CHECK(p.countCode("CON-UNSUPPORTED-OPTION") == 4);
    CHECK(p.countCode("CON-UNKNOWN-OPTION") == 1);
    CHECK(p.countCode("CON-PARSE") == 1);
    CHECK(p.countCode("CON-UNMATCHED") == 0);
    CHECK(p.set.ignoredCommands.at("set_false_path") == 3);
    CHECK(p.set.ignoredCommands.at("set_max_delay") == 1);
}

TEST_CASE("Errors, unsupported and ignored commands are reported", "[constraints]") {
    FakeResolver r;
    auto p = parse("create_clock -period 10 [get_ports nosuch]\n"         // unmatched
                   "create_clock -period 10 -bogus 3 -name x\n"           // unknown option
                   "create_clock -period abc -name y\n"                   // bad period
                   "set_clock_groups -group a -group b\n"                 // missing kind
                   "set_false_path -rise_through [get_ports clk]\n"       // ignored (args not evaluated)
                   "set_multicycle_path 2 -to [get_ports rst_n]\n"
                   "set_multicycle_path 3 -to [get_ports rst_n]\n"
                   "namespace eval ns { puts x }\n"                       // unsupported Tcl
                   "frobnicate 1 2\n"                                     // unknown
                   "get_ports -filter {IOSTANDARD == LVCMOS18} clk\n"    // unavailable property
                   "create_clock -period 1 {clk\n",                       // unterminated
                   r);
    CHECK(p.countCode("CON-UNMATCHED") == 1);
    CHECK(p.countCode("CON-UNKNOWN-OPTION") == 1);
    CHECK(p.countCode("CON-PARSE") >= 3);
    CHECK(p.countCode("CON-UNSUPPORTED-COMMAND") == 1);
    CHECK(p.countCode("CON-UNKNOWN-COMMAND") == 1);
    CHECK(p.countCode("CON-UNSUPPORTED-OPTION") == 2);
    CHECK(p.countCode("CON-IGNORED") == 1);
    CHECK(p.set.ignoredCommands.at("set_multicycle_path") == 2);
    CHECK(p.set.ignoredCommands.at("set_false_path") == 1);
    // Arguments of ignored commands are not evaluated (no get_ports query for them).
    CHECK(std::ranges::count(r.queries, std::string("ports:clk")) == 1);
}

TEST_CASE("set_input_delay -clock assigns ports to a clock", "[constraints]") {
    FakeResolver r;
    auto p = parse("set_input_delay -clock [get_clocks clk] -max 2.5 [get_ports {data[0] data[1]}]\n"
                   "set_input_delay 1.0 -clock_fall -clock clk_b [get_ports rst_n]\n"
                   "set_input_delay 1.0 [get_ports clk]\n", // no clock: no domain
                   r);
    REQUIRE(p.set.inputDelays.size() == 2);
    CHECK(p.set.inputDelays[0].clock == "clk");
    CHECK(p.set.inputDelays[0].bits.size() == 2);
    CHECK(p.set.inputDelays[1].clock == "clk_b");
    CHECK(p.set.inputDelays[1].clockFall);
    CHECK(p.set.ignoredCommands.at("set_input_delay (without -clock)") == 1);
    REQUIRE(p.set.unreferencedPortDelays.size() == 1);
    CHECK(p.set.unreferencedPortDelays.front().direction == ir::PortDir::In);
    CHECK(p.set.unreferencedPortDelays.front().loc.line == 3);
}

TEST_CASE("set_output_delay -clock names the clock outputs are sampled with", "[constraints]") {
    FakeResolver r;
    auto p = parse("set_output_delay -clock [get_clocks clk] -max 1 [get_ports {data[0] data[1]}]\n"
                   "set_output_delay -add_delay -clock clk_b -clock_fall -min -1 [get_ports rst_n]\n"
                   "set_output_delay 0 [get_ports clk]\n", // no clock: nothing to check
                   r);
    REQUIRE(p.set.outputDelays.size() == 2);
    CHECK(p.set.outputDelays[0].clock == "clk");
    CHECK(p.set.outputDelays[0].bits.size() == 2);
    CHECK(p.set.outputDelays[1].clock == "clk_b");
    CHECK(p.set.outputDelays[1].clockFall);
    CHECK(p.set.inputDelays.empty());
    CHECK(p.set.ignoredCommands.at("set_output_delay (without -clock)") == 1);
    REQUIRE(p.set.unreferencedPortDelays.size() == 1);
    CHECK(p.set.unreferencedPortDelays.front().direction == ir::PortDir::Out);
    CHECK(p.set.unreferencedPortDelays.front().bits.size() == 1);
}

TEST_CASE("Port delays require a finite delay, one clock operand and a port list", "[constraints]") {
    for (const std::string command : {"set_input_delay", "set_output_delay"}) {
        CAPTURE(command);
        FakeResolver r;
        auto p = parse(command + " -clock clk [get_ports rst_n]\n" +
                       command + " -clock clk 1 2 [get_ports rst_n]\n" +
                       command + " -clock clk NaN [get_ports rst_n]\n" +
                       command + " -clock clk 1e309 [get_ports rst_n]\n" +
                       command + " -clock clk 0 [get_ports rst_n] data[0]\n" +
                       command + " -clock [get_ports clk] 0 [get_ports rst_n]\n" +
                       command + " -clock [get_clocks {clk clk_b}] 0 [get_ports rst_n]\n" +
                       command + " -clock clk -clock clk_b 0 [get_ports rst_n]\n" +
                       command + " -clock clk 0 [get_clocks clk]\n" +
                       command + " -bogus -clock clk 0 [get_ports rst_n]\n" +
                       command + " -clock clk -quiet -reference_pin [get_ports {clk clk_b}] 0 [get_ports rst_n]\n" +
                       command + " -clock clk 0 [get_ports -quiet missing]\n" +
                       command + " -clock clk 0 [get_ports missing]\n" +
                       command + " -quiet -verbose -clock clk -.25 [get_ports rst_n]\n" +
                       command + " -clock clk { 1.25e-3 } [get_ports {data[0] data[1]}]\n" +
                       "set period [get_property PERIOD [get_clocks -of_objects [get_ports clk]]]\n" +
                       command + " -clock clk [expr $period/2] [get_ports rst_n]\n", r);
        const auto& delays = command == "set_input_delay" ? p.set.inputDelays : p.set.outputDelays;
        REQUIRE(delays.size() == 4);
        CHECK(delays[0].loc.line == 7);
        REQUIRE(delays[0].clockQuery);
        const auto& candidates = delays[0].clockQuery->candidates;
        REQUIRE(candidates.size() == 2);
        CHECK(candidates[0].name == "clk");
        CHECK(candidates[1].name == "clk_b");
        CHECK(delays[1].loc.line == 14);
        CHECK(delays[2].loc.line == 15);
        CHECK(delays[2].bits.size() == 2);
        CHECK(delays[3].loc.line == 17);
        CHECK(p.countCode("CON-PARSE") == 9);
        CHECK(p.countCode("CON-UNKNOWN-OPTION") == 1);
        CHECK(p.countCode("CON-UNSUPPORTED-OPTION") == 0);
        CHECK(p.countCode("CON-UNMATCHED") == 2);
    }
}

TEST_CASE("Port delays check direction before using aliases and accept bidirectional ports", "[constraints]") {
    const auto d = test::buildDesign(R"(
        module top(input [1:0] d, output [1:0] q, inout wire io);
            assign q = d;
        endmodule
    )", "top");
    graph::DesignView view(*d.design);
    DesignObjectResolver resolver(view);
    const auto result = parse(
        "set_input_delay -clock c 1 [get_ports {q[0]}]\n"
        "set_output_delay -clock c 1 d\n"
        "set_input_delay -clock c 1 [get_ports {d q}]\n"
        "set_input_delay -clock c 1 [get_ports {d[1] io}]\n"
        "set_output_delay -clock c 1 [get_ports {q[0] io}]\n", resolver);
    CHECK(result.countCode("CON-PARSE") == 3);
    REQUIRE(result.set.inputDelays.size() == 2);
    REQUIRE(result.set.outputDelays.size() == 1);
    std::vector<std::string> mixed;
    for (const auto& bit : result.set.inputDelays.front().bits)
        mixed.push_back(view.name(bit));
    CHECK(mixed == std::vector<std::string>{"top.d[0]", "top.d[1]"});
    std::vector<std::string> inputs, outputs;
    for (const auto& bit : result.set.inputDelays.back().bits)
        inputs.push_back(view.name(bit));
    for (const auto& bit : result.set.outputDelays.front().bits)
        outputs.push_back(view.name(bit));
    CHECK(inputs == std::vector<std::string>{"top.d[1]", "top.io"});
    CHECK(outputs == std::vector<std::string>{"top.q[0]", "top.io"});
}

TEST_CASE("Port queries filter declared names, directions and net selections", "[constraints]") {
    const auto d = test::buildDesign(R"(
        module top(input [3:2] d, output [4:5] q, inout wire io);
            assign q = d;
        endmodule
    )", "top");
    graph::DesignView view(*d.design);
    DesignObjectResolver r(view);
    const auto p = parse(R"(
        set_input_delay -clock c 1 [get_ports -filter {NAME != "d[2]" && DIRECTION == IN} d]
        set_output_delay -clock c 1 [get_ports -of_objects [get_nets q] -filter {NAME == "q[4]"}]
        set_output_delay -clock c 1 [get_ports -regexp -nocase -filter {DIRECTION == OUT} {Q\[5\]}]
        set_output_delay -clock c 1 [get_ports -regexp -filter {NAME =~ {q\[4\]} && DIRECTION == OUT}]
        set_output_delay -clock c 1 [get_ports -filter {DIRECTION == INOUT}]
        set_output_delay -clock c 1 [get_ports -quiet -filter {NAME == missing}]
        set_output_delay -clock c 1 [get_ports -quiet -filter {IOSTANDARD == LVCMOS18} q]
        set_output_delay -clock c 1 [get_ports -quiet -filter {DIRECTION !=} q]
        set_output_delay -clock c 1 [get_ports -quiet -filter {!NAME} q]
        set_output_delay -clock c 1 [get_ports -regexp {(}]
    )", r);
    REQUIRE(p.set.inputDelays.size() == 1);
    REQUIRE(p.set.inputDelays.front().bits.size() == 1);
    CHECK(view.name(p.set.inputDelays.front().bits.front()) == "top.d[3]");
    REQUIRE(p.set.outputDelays.size() == 4);
    std::vector<std::string> outputs;
    for (const auto& delay : p.set.outputDelays) {
        REQUIRE(delay.bits.size() == 1);
        outputs.push_back(view.name(delay.bits.front()));
    }
    CHECK(outputs == std::vector<std::string>{"top.q[4]", "top.q[5]", "top.q[4]", "top.io"});
    CHECK(p.countCode("CON-UNSUPPORTED-OPTION") == 1);
    CHECK(p.countCode("CON-PARSE") == 3);
}

TEST_CASE("All port collections respect direction and current instance", "[constraints][scoped]") {
    const auto d = test::buildDesign(R"(
        module endpoint(input clk, din, output reg q, inout io);
            always @(posedge clk) q <= din;
        endmodule
        module top(input clk, d, other, output q, inout io);
            endpoint u(clk, d, q, io);
        endmodule
    )", "top");
    graph::DesignView view(*d.design);
    DesignObjectResolver r(view);
    const auto p = parse(R"(
        current_instance u
        set_input_delay -clock c 1 [all_inputs -quiet]
        set_output_delay -clock c 1 [get_ports -scoped_to_current_instance -regexp {q}]
        current_instance
        set_output_delay -clock c 1 [all_outputs -verbose]
        set_output_delay -clock c 1 [all_outputs unexpected]
    )", r);
    REQUIRE(p.set.inputDelays.size() == 1);
    CHECK(p.set.inputDelays.front().portNames == std::vector<std::string>{"u/clk", "u/din", "u/io"});
    REQUIRE(p.set.outputDelays.size() == 2);
    CHECK(p.set.outputDelays.front().portNames == std::vector<std::string>{"u/q"});
    CHECK(p.set.outputDelays.back().portNames == std::vector<std::string>{"q", "io"});
    CHECK(p.countCode("CON-PARSE") == 1);
}

TEST_CASE("All clocks yields the declared clocks available when queried", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"(
        set empty [all_clocks]
        create_clock -name {source*} -period 10 [get_ports clk]
        set early [all_clocks -quiet]
        create_generated_clock -name generated -source [get_ports clk] -divide_by 2 [get_ports clk_b]
        set both [all_clocks -verbose]
        if {[llength $empty] == 0 && [llength $early] == 1 && [llength $both] == 2} {
            set_false_path -from [lindex $both 0] -to [lindex $both end]
        }
        foreach c $both {
            set_false_path -from $c -to [get_ports rst_n]
        }
        set_false_path -from [all_clocks -bogus] -to [get_ports rst_n]
        set_false_path -from [all_clocks source] -to [get_ports rst_n]
    )", r);
    REQUIRE(p.set.clockExceptions.size() == 1);
    const auto& pair = p.set.clockExceptions.front();
    REQUIRE(pair.fromQueries.size() == 1);
    REQUIRE(pair.fromQueries[0]->candidates.size() == 1);
    CHECK(pair.fromQueries[0]->candidates[0].name == "source*");
    CHECK(pair.fromQueries[0]->candidates[0].exactClockName);
    REQUIRE(pair.toQueries.size() == 1);
    REQUIRE(pair.toQueries[0]->candidates.size() == 1);
    CHECK(pair.toQueries[0]->candidates[0].name == "generated");
    REQUIRE(p.set.pathExceptions.size() == 2);
    const auto& first = p.set.pathExceptions[0].fromClockQueries;
    const auto& second = p.set.pathExceptions[1].fromClockQueries;
    REQUIRE(first.size() == 1);
    REQUIRE(second.size() == 1);
    CHECK(first[0]->candidates[0].name == "source*");
    CHECK(second[0]->candidates[0].name == "generated");
    CHECK(p.countCode("CON-UNKNOWN-OPTION") == 1);
    CHECK(p.countCode("CON-PARSE") == 1);
}

TEST_CASE("Tcl clock lists contain snapshotted members and preserve literal object names", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"(
        create_clock -name {base*} -period 10 [get_ports clk]
        set early [get_clocks base*]
        set empty [get_clocks -quiet missing]
        create_clock -name base_b -period 15 [get_ports clk_b]
        set both [get_clocks {base* base_b}]
        set original [lindex [get_clocks -regexp {^base[*]$}] 0]
        set port [lindex [get_clocks -of_objects [get_ports clk_b]] 0]
        if {[llength $early] == 1 && [llength $empty] == 0 && [llength $both] == 2 &&
            [llength [concat $early $early]] == 2 && $original eq {base*} && $port eq {base_b}} {
            set_false_path -from $original -to $port
        }
        foreach c [get_clocks -filter {PERIOD < 12 && !IS_VIRTUAL}] {
            set_false_path -from $c -to [get_ports rst_n]
        }
    )", r);
    REQUIRE(p.set.clockExceptions.size() == 1);
    const auto& pair = p.set.clockExceptions.front();
    REQUIRE(pair.fromQueries.size() == 1);
    CHECK(pair.fromQueries[0]->candidates.at(0).name == "base*");
    CHECK(pair.fromQueries[0]->candidates.at(0).exactClockName);
    REQUIRE(pair.toQueries.size() == 1);
    CHECK(pair.toQueries[0]->candidates.at(0).name == "base_b");
    REQUIRE(p.set.pathExceptions.size() == 1);
    REQUIRE(p.set.pathExceptions[0].fromClockQueries.size() == 1);
    CHECK(p.set.pathExceptions[0].fromClockQueries[0]->candidates.at(0).name == "base*");
    CHECK(p.diags.empty());
}

TEST_CASE("Unresolved clock collections skip Tcl conditions and loops", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"(
        create_clock -name base -period 10 [get_ports clk]
        set expanded [get_clocks -include_generated_clocks base]
        if {[llength $expanded] == 0} {
            create_clock -name wrong_empty -period 5
        } else {
            create_clock -name wrong_nonempty -period 5
        }
        foreach c $expanded { create_clock -name wrong_loop -period 5 }
        set mixed [concat [get_clocks base] invalid]
        if {[llength $mixed] == 1} { create_clock -name wrong_mixed -period 5 }
        set_false_path -from [lindex $expanded 0] -to [get_ports rst_n]
        set_false_path -from $expanded -to [get_ports rst_n]
    )", r);
    REQUIRE(p.set.clocks.size() == 1);
    CHECK(p.set.clocks[0].name == "base");
    REQUIRE(p.set.pathExceptions.size() == 1);
    REQUIRE(p.set.pathExceptions[0].fromClockQueries.size() == 1);
    CHECK(p.set.pathExceptions[0].fromClockQueries[0]->includeGenerated);
    CHECK(p.countCode("CON-TCL-CLOCK-COLLECTION") == 4);
    CHECK(p.countCode("CON-TCL-DEFERRED-CONDITION") == 2);
    CHECK(p.countCode("CON-TCL-DEFERRED-OPERAND") == 1);
}

TEST_CASE("An empty clock target does not replace a real clock or create a virtual one", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"(
        create_clock -name c -period 10 [get_ports clk]
        create_clock -name c -period 40 [get_ports -quiet -filter {NAME == missing}]
        create_clock -name virtual_only -period 5
    )", r);
    CHECK(p.countCode("CON-UNMATCHED") == 1);
    CHECK(p.countCode("CON-DUPLICATE-CLOCK") == 0);
    REQUIRE(p.set.clocks.size() == 2);
    CHECK(p.set.clocks[0].name == "c");
    CHECK(p.set.clocks[0].periodNs == 10);
    CHECK(p.set.clocks[0].sources.size() == 1);
    CHECK(p.set.clocks[1].name == "virtual_only");
    CHECK(p.set.clocks[1].sources.empty());
}

TEST_CASE("Scoped port delays bind to the connected top-level port bits", "[constraints][scoped]") {
    const auto d = test::buildDesign(R"(
        module endpoint(input clk, input [1:0] din, output reg [1:0] dout);
            always @(posedge clk) dout <= din;
        endmodule
        module shell(input clk, input [1:0] d, output [1:0] q);
            wire [1:0] w;
            endpoint u(clk, d, w);
            assign q = w;
        endmodule
        module top(input clk, input [3:2] d, output [7:6] q, output mirror, output internal);
            wire through_logic;
            shell direct(clk, d, q);
            assign mirror = q[7];
            endpoint masked(clk, ~d, {through_logic, internal});
        endmodule
    )", "top");
    graph::DesignView view(*d.design);
    DesignObjectResolver resolver(view);
    test::TempDir dir;
    dir.write("endpoint constraints.xdc",
        "set_input_delay -clock c 1 [get_ports {din[1]}]\n"
        "set_output_delay -clock c 1 [get_ports -scoped_to_current_instance dout]\n");
    const auto result = parse("read_xdc -ref endpoint {endpoint constraints.xdc}\n"
                              "set_input_delay -clock c 1 [get_pins {direct/u/din[1]}]\n",
                              resolver, dir.path() / "t.sdc");
    CHECK(result.countCode("CON-PARSE") == 3);
    REQUIRE(result.set.inputDelays.size() == 1);
    REQUIRE(result.set.inputDelays.front().bits.size() == 1);
    CHECK(view.name(result.set.inputDelays.front().bits.front()) == "top.d[3]");
    REQUIRE(result.set.outputDelays.size() == 2);
    std::vector<std::vector<std::string>> outputs;
    for (const auto& delay : result.set.outputDelays) {
        auto& names = outputs.emplace_back();
        for (const auto& bit : delay.bits)
            names.push_back(view.name(bit));
    }
    std::ranges::sort(outputs);
    CHECK(outputs == std::vector<std::vector<std::string>>{{"top.internal"}, {"top.q[6]", "top.q[7]", "top.mirror"}});
}

TEST_CASE("Vivado clock overrides: the same name (also with -add), the same source without -add", "[constraints]") {
    FakeResolver r;
    // the Digilent master XDC: two clocks named sys_clk_pin, and the 100 MHz one twice
    auto p = parse("create_clock -add -name sys_clk_pin -period 83.333 [get_ports clk]\n"
                   "create_clock -add -name sys_clk_pin -period 10.000 [get_ports clk_b]\n"
                   "create_clock -period 10.000 -name sys_clk_pin -add [get_ports clk_b]\n",
                   r);
    CHECK(p.countCode("CON-DUPLICATE-CLOCK") == 2);
    REQUIRE(p.set.clocks.size() == 1);
    CHECK(p.set.clocks[0].periodNs == 10.0);
    CHECK(p.set.clocks[0].loc.line == 3);
    // a second clock on the same port without -add replaces the first
    auto q = parse("create_clock -name a -period 10 [get_ports clk]\n"
                   "create_clock -name b -period 5 [get_ports clk]\n",
                   r);
    REQUIRE(q.set.clocks.size() == 1);
    CHECK(q.set.clocks[0].name == "b");
    // negative: with -add (another name) both stay; clocks on other ports stay
    auto k = parse("create_clock -name a -period 10 [get_ports clk]\n"
                   "create_clock -name b -period 5 -add [get_ports clk]\n"
                   "create_clock -name c -period 4 [get_ports clk_b]\n",
                   r);
    CHECK(k.countCode("CON-DUPLICATE-CLOCK") == 0);
    CHECK(k.set.clocks.size() == 3);
}

TEST_CASE("Redefinition replaces a clock unless -add", "[constraints]") {
    FakeResolver r;
    auto p = parse("create_clock -name c -period 10 [get_ports clk]\n"
                   "create_clock -name c -period 5 [get_ports clk]\n"
                   "create_clock -name c2 -period 7 -add [get_ports clk]\n",
                   r);
    CHECK(p.countCode("CON-DUPLICATE-CLOCK") == 1);
    REQUIRE(p.set.clocks.size() == 2);
    CHECK(p.set.clocks[0].periodNs == 5.0);
}

TEST_CASE("Design resolver: ports, bits, hierarchical nets, pins and register pins", "[constraints]") {
    auto b = test::buildDesign("module leaf(input ck, input [3:0] d, output reg [3:0] q);\n"
                               "  always @(posedge ck) q <= d;\n"
                               "endmodule\n"
                               "module top(input clk, input [3:0] din, output [3:0] y);\n"
                               "  wire gclk = clk;\n"
                               "  genvar i;\n"
                               "  generate for (i = 0; i < 1; i = i + 1) begin : g\n"
                               "    leaf u_leaf (.ck(gclk), .d(din), .q(y));\n"
                               "  end endgenerate\n"
                               "endmodule\n",
                               "top");
    graph::DesignView view(*b.design);
    DesignObjectResolver r(view);

    auto ports = r.ports("clk", false);
    REQUIRE(ports.size() == 1);
    CHECK(view.name(ports[0].bits.at(0)) == "top.clk");
    CHECK(r.ports("din[2]", false).at(0).bits.size() == 1);
    CHECK(r.ports("din[*]", false).at(0).bits.size() == 4);
    CHECK(r.ports("din", false).at(0).bits.size() == 4);
    CHECK(r.ports("c*", false).size() == 1);

    CHECK(r.nets("gclk", false, false).size() == 1);
    CHECK(r.nets("q", false, false).empty());
    CHECK(r.nets("q", true, false).size() == 1); // -hierarchical matches below any level
    auto qnet = r.nets("g[0].u_leaf/q", false, false);
    REQUIRE(qnet.size() == 1);
    CHECK(view.name(qnet[0].bits.at(3)) == "top.g[0].u_leaf.q[3]");

    auto pin = r.pins("g[0].u_leaf/ck", false, false);
    REQUIRE(pin.size() == 1);
    CHECK(view.name(pin[0].bits.at(0)) == "top.g[0].u_leaf.ck");

    auto regq = r.pins("g[0].u_leaf/q_reg[1]/Q", false, false);
    REQUIRE(regq.size() == 1);
    CHECK(view.name(regq[0].bits.at(0)) == "top.g[0].u_leaf.q[1]");
    auto regc = r.pins("*/q_reg[0]/C", true, false);
    REQUIRE(regc.size() == 1);
    CHECK(view.name(regc[0].bits.at(0)) == "top.g[0].u_leaf.ck");
}

TEST_CASE("Gowin pin aliases preserve direct matches and reject ambiguous flattened names", "[constraints][gowin]") {
    auto b = test::buildDesign(R"(
module divider(input clk, output CLKOUT); assign CLKOUT = clk; endmodule
module local_alias(input clk);
    divider \phy/serdes/divider (.clk(clk), .CLKOUT());
endmodule
module physical_leaf(input clk);
    divider divider(.clk(clk), .CLKOUT());
endmodule
module physical_phy(input clk);
    physical_leaf serdes(.clk(clk));
endmodule
module partial_phy(input clk);
    divider \serdes/divider (.clk(clk), .CLKOUT());
endmodule
module preferred(input clk);
    divider \phy/serdes/divider (.clk(clk), .CLKOUT());
    physical_phy phy(.clk(clk));
endmodule
module ambiguous(input clk);
    divider \phy/serdes/divider (.clk(clk), .CLKOUT());
    partial_phy phy(.clk(clk));
endmodule
module generated(input clk);
    if (1'b1) begin : \phy/serdes/divider
        divider child(.clk(clk), .CLKOUT());
    end
endmodule
module top(input clk);
    local_alias only_alias(.clk(clk));
    preferred real_path(.clk(clk));
    ambiguous collision(.clk(clk));
    generated generated_scope(.clk(clk));
endmodule
)", "top");
    graph::DesignView view(*b.design);
    DesignObjectResolver general(view);
    DesignObjectResolver gowin(view, true);
    const auto alias = "only_alias/phy/serdes/divider/CLKOUT";
    CHECK(general.pins(alias, false, false).empty());
    const auto resolved = gowin.pins(alias, false, false);
    REQUIRE(resolved.size() == 1);
    CHECK(resolved[0].name == "only_alias/\\phy/serdes/divider /CLKOUT");
    CHECK(gowin.pins("ONLY_ALIAS/PHY/SERDES/DIVIDER/clkout", false, true).size() == 1);
    CHECK(gowin.pins("only_alias/phy/*/divider/CLKOUT", false, false).empty());
    const auto direct = gowin.pins("real_path/phy/serdes/divider/CLKOUT", false, false);
    REQUIRE(direct.size() == 1);
    CHECK(direct[0].name == "real_path/phy/serdes/divider/CLKOUT");
    CHECK(gowin.pins("collision/phy/serdes/divider/CLKOUT", false, false).empty());
    CHECK(gowin.pins("generated_scope/phy/serdes/divider/CLKOUT", false, false).empty());
}

TEST_CASE("Design resolver: ports of unpacked arrays are named per element, as in Vivado", "[constraints][array-port]") {
    // taxi: `output wire sfp_led[2]` constrained with get_ports {sfp_led[*]},
    // `output wire [1:0] sfp_rs[4]` with get_ports {sfp_rs[*][*]}
    auto b = test::buildDesign("module leaf(input wire ck, input wire [1:0] v[0:2]);\n"
                               "endmodule\n"
                               "module top(input wire clk, input wire d[2], output wire led[2],\n"
                               "           output wire [1:0] rs[4], input wire [3:0] bus);\n"
                               "  assign led = d;\n"
                               "  assign rs[0] = 2'b01; assign rs[1] = 2'b10; assign rs[2] = bus[1:0]; assign rs[3] = bus[3:2];\n"
                               "  leaf u(.ck(clk), .v(rs[0:2]));\n"
                               "endmodule\n",
                               "top", frontend::LanguageStd::SystemVerilog2017);
    graph::DesignView view(*b.design);
    DesignObjectResolver r(view);
    // one-bit elements: led[0], led[1]
    const auto leds = r.ports("led[*]", false);
    REQUIRE(leds.size() == 2);
    for (const auto& o : leds)
        CHECK(o.bits.size() == 1);
    const auto led0 = r.ports("led[0]", false);
    REQUIRE(led0.size() == 1);
    REQUIRE(led0[0].bits.size() == 1);
    // [2] is [0:1]: element 0 is the left one, at the higher offset
    CHECK(led0[0].bits[0].bit == 1);
    CHECK(r.ports("led[1]", false).at(0).bits.at(0).bit == 0);
    // vector elements: rs[3] is two bits, rs[*][*] every bit (one object per element)
    CHECK(r.ports("rs[3]", false).at(0).bits.size() == 2);
    const auto rsBit = r.ports("rs[2][1]", false);
    REQUIRE(rsBit.size() == 1);
    REQUIRE(rsBit[0].bits.size() == 1);
    CHECK(rsBit[0].bits[0].bit == 1 * 2 + 1); // [4] = [0:3]: element 2 at offset 1
    std::size_t bits = 0;
    for (const auto& o : r.ports("rs[*][*]", false))
        bits += o.bits.size();
    CHECK(bits == 8);
    // instance pins of an array port: u/v[2]
    CHECK(r.pins("u/v[2]", false, false).size() == 1);
    // negative: an index outside the array, and a vector port keeps its bit selects only
    CHECK(r.ports("led[2]", false).empty());
    CHECK(r.ports("rs[4]", false).empty());
    CHECK(r.ports("bus[3]", false).at(0).bits.size() == 1);
    CHECK(r.ports("bus[3][0]", false).empty());
}

TEST_CASE("Options can be abbreviated to a unique prefix", "[constraints]") {
    FakeResolver r;
    auto p = parse("create_clock -name c -per 10 [get_ports clk]\n"
                   "set_clock_groups -async -group c -group d\n",
                   r);
    REQUIRE(p.set.clocks.size() == 1);
    CHECK(p.set.clocks[0].periodNs == 10.0);
    REQUIRE(p.set.groups.size() == 1);
    CHECK(p.set.groups[0].kind == GroupKind::Asynchronous);
    CHECK(p.countCode("CON-UNKNOWN-OPTION") == 0);
    // negative: an ambiguous prefix is still unknown (-p: -period or nothing else? -physically_exclusive)
    auto q = parse("set_clock_groups -a -group c -group d\n", r); // -asynchronous or -allow_paths
    CHECK(q.countCode("CON-UNKNOWN-OPTION") == 1);
}

TEST_CASE("Tcl subset: expr, if/elseif/else, foreach, for, while, break, continue, list commands", "[constraints]") {
    FakeResolver r;
    auto p = parse("set n 0\n"
                   "foreach {name per} {clk 10 clk_b 4} {\n"
                   "    incr n\n"
                   "    create_clock -name $name -period [expr {$per * 2}] [get_ports $name]\n"
                   "}\n"
                   "set fast [expr {min(10.0, 4)}]\n"
                   "if {$fast < 5 && $n == 2} then { create_clock -name ok1 -period 1 } else { create_clock -name bad1 -period 1 }\n"
                   "if {$n > 5} { create_clock -name bad2 -period 1 } elseif {[llength {a b c}] == 3} {\n"
                   "    create_clock -name ok2 -period 1\n"
                   "}\n"
                   "set v [if {0} {expr 1} {expr 2}]\n"
                   "create_clock -name val$v -period 1\n"
                   "set acc {}\n"
                   "for {set i 0} {$i < 10} {incr i} {\n"
                   "    if {$i == 1} continue\n"
                   "    if {$i == 3} { break }\n"
                   "    lappend acc $i\n"
                   "}\n"
                   "create_clock -name acc[llength $acc] -period [lindex $acc end]\n"
                   "set k 0\n"
                   "while {$k < 3} { incr k 2 }\n"
                   "create_clock -name k$k -period 1\n"
                   "create_clock -name e[expr {7 / 2}]_[expr {7 / 2.0}]_[expr {\"ab\" eq \"ab\"}] -period 1\n"
                   "puts \"done $n\"\n",
                   r);
    CHECK(p.diags.empty());
    std::vector<std::string> names;
    for (const auto& c : p.set.clocks)
        names.push_back(c.name);
    CHECK(names == std::vector<std::string>{"clk", "clk_b", "ok1", "ok2", "val2", "acc2", "k4", "e3_3.5_1"});
    CHECK(p.set.clocks[1].periodNs == 8.0);
    CHECK(p.set.clocks[5].periodNs == 2.0); // acc = {0 2}: lindex end
    CHECK(p.set.clocks[1].loc.line == 4);   // commands in loop bodies keep their line
}

TEST_CASE("Tcl subset: errors in expressions and loops are reported and skip the command", "[constraints]") {
    FakeResolver r;
    auto p = parse("set x [expr {1 +}]\n"                                   // syntax error
                   "if {$nosuch} { create_clock -name bad -period 1 }\n"    // undefined variable
                   "if {\"abc\"} { create_clock -name bad2 -period 1 }\n"    // not a boolean
                   "expr {\"a\" + 1}\n"                                     // non-numeric operand
                   "while {1} { }\n"                                        // runaway loop
                   "foreach a {1 2} {3 4} { }\n",                           // several lists
                   r);
    CHECK(p.set.clocks.empty());
    CHECK(p.countCode("CON-PARSE") == 5);
    CHECK(p.countCode("CON-UNSUPPORTED-COMMAND") == 1);
}

TEST_CASE("Tcl unset variable reads cannot supply empty values or partial names", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"(
set blank {}
set {} retained
if {[set blank] eq ""} { create_clock -name known_empty -period 1 }
if {0 && [set never_evaluated]} { create_clock -name impossible -period 1 }
if {[set bypass] eq ""} { create_clock -name guessed_read -period 1 }
if {[set bypass; set blank] eq ""} { create_clock -name guessed_sequence -period 1 }
if {"$bypass" eq ""} { create_clock -name guessed_quoted -period 1 }
if {$bypass eq ""} { create_clock -name guessed_condition -period 1 }
set [set missing_name] changed
if {[set {}] eq "retained"} { create_clock -name retained -period 1 }
create_clock -name prefix_${missing_suffix} -period 1
)", r);
    REQUIRE(p.set.clocks.size() == 2);
    CHECK(p.set.clocks[0].name == "known_empty");
    CHECK(p.set.clocks[1].name == "retained");
    CHECK(p.countCode("CON-PARSE") == 6);
    CHECK(p.countCode("CON-TCL-DEFERRED-CONDITION") == 4);
    CHECK(std::ranges::all_of(p.diags, [](const Diagnostic& d) {
        return d.code != "CON-PARSE" || d.isError();
    }));
}

TEST_CASE("Design resolver: cells, instances, filters, regexp, clocks of cells and periods", "[constraints]") {
    auto b = test::buildDesign("module sync2(input clk, input d, output q, output [1:0] c);\n"
                               "  (* ASYNC_REG = \"TRUE\" *) reg s1_reg;\n"
                               "  (* ASYNC_REG = \"TRUE\" *) reg s2_reg;\n"
                               "  reg [1:0] cnt_reg;\n"
                               "  always @(posedge clk) begin s1_reg <= d; s2_reg <= s1_reg; cnt_reg <= cnt_reg + 2'd1; end\n"
                               "  assign q = s2_reg;\n"
                               "  assign c = cnt_reg;\n"
                               "endmodule\n"
                               "module top(input clk_a, input clk_b, input d, output q0, output q1, output [3:0] c);\n"
                               "  reg a_reg;\n"
                               "  always @(posedge clk_a) a_reg <= d;\n"
                               "  sync2 u_s0 (.clk(clk_b), .d(a_reg), .q(q0), .c(c[1:0]));\n"
                               "  sync2 u_s1 (.clk(clk_b), .d(a_reg), .q(q1), .c(c[3:2]));\n"
                               "endmodule\n",
                               "top");
    graph::DesignView view(*b.design);
    DesignObjectResolver r(view);

    auto p = parse("create_clock -name ca -period 10 [get_ports clk_a]\n"
                   "create_generated_clock -name cd -source [get_ports clk_a] -divide_by 4 [get_ports clk_b]\n"
                   "set n 0\n"
                   "foreach inst [get_cells -hier -filter {REF_NAME == sync2 || ORIG_REF_NAME == sync2}] {\n"
                   "    puts $inst\n"
                   "    set ffs [get_cells -quiet -hier -regexp {.*/s[12]_reg_reg} -filter \"PARENT == $inst\"]\n"
                   "    set bits [get_cells -quiet -hier -regexp {.*/cnt_reg_reg\\[\\d+\\]} -filter \"PARENT == $inst\"]\n"
                   "    set async [get_cells -quiet -hier -filter \"PARENT == $inst && ASYNC_REG == TRUE\"]\n"
                   "    if {[llength $ffs] == 2 && [llength $bits] == 2 && [llength $async] == 2} { incr n }\n"
                   "    set clk [get_clocks -of_objects [get_cells \"$inst/s1_reg_reg $inst/s2_reg_reg\"]]\n"
                   "    if {[llength $clk] == 1} { incr n }\n"
                   "}\n"
                   "set p [get_property -min PERIOD [get_clocks {ca cd}]]\n"
                   "create_clock -name n${n}_p$p -period 1\n"
                   "set unknown [get_property PERIOD [get_clocks -of_objects [get_cells u_s0/s1_reg_reg]]]\n"
                   "create_clock -name u_$unknown -period 1\n"
                   "set top [get_cells -filter {IS_SEQUENTIAL}]\n"
                   "create_clock -name top[llength $top]_[get_property REF_NAME [get_cells u_s1]] -period 1\n",
                   r);
    CHECK(p.countCode("CON-TCL-DEFERRED-OPERAND") == 1);
    CHECK(p.diags.size() == 1);
    REQUIRE(p.set.clocks.size() == 4);
    CHECK(p.set.clocks[2].name == "n4_p10.0"); // two instances x two checks; min(10, 40)
    CHECK(p.set.clocks[3].name == "top1_sync2");

    auto s1 = r.cells("u_s0/s1_reg_reg", false, false);
    REQUIRE(s1.size() == 1);
    REQUIRE(r.cellClocks(s1[0]).size() == 1);
    CHECK(view.name(r.cellClocks(s1[0])[0]) == "top.u_s0.clk");
    auto cells = r.cells("u_*", false, false);
    CHECK(cells.size() == 2); // instances only (registers are below them)
    CHECK(std::ranges::all_of(cells, [](const Object& o) { return o.instance && o.bits.empty(); }));
    auto regs = r.cellsRegexp(".*/cnt_reg_reg\\[1\\]", true, false);
    REQUIRE(regs.size() == 2);
    CHECK(regs[0].name == "u_s0/cnt_reg_reg[1]");
    CHECK(regs[0].bits.size() == 1);
    CHECK(r.cellProperty(regs[0], "PARENT") == "u_s0");
    CHECK_FALSE(r.cellProperty(regs[0], "REF_NAME").has_value());
    CHECK(r.cellProperty(cells[0], "REF_NAME") == "sync2");

    // Invalid expressions abort the assignment or defer its value. A valid query can return an empty collection.
    auto q = parse("set a [get_cells -hier -filter {ars_ff1 == TRUE}]\n"
                   "set b [get_cells -hier -regexp {(}]\n"
                   "set c [get_cells -hier -filter {REF_NAME ==}]\n"
                   "set d [get_cells -hier -filter {REF_NAME == nosuch}]\n"
                   "if {[info exists b] || [info exists c]} {create_clock -name invalid -period 1}\n"
                   "create_clock -name invalid[llength $a] -period 1\n"
                   "create_clock -name x[llength $d] -period 1\n",
                   r);
    CHECK(q.countCode("CON-UNSUPPORTED-OPTION") == 1);
    CHECK(q.countCode("CON-PARSE") == 2); // invalid regular expression and missing filter operand
    CHECK(q.countCode("CON-UNMATCHED") == 1);
    CHECK(q.countCode("CON-TCL-DEFERRED-OPERAND") == 1);
    REQUIRE(q.set.clocks.size() == 1);
    CHECK(q.set.clocks[0].name == "x0");
}

TEST_CASE("Design resolver: netlist traversal of flip-flop pins, nets and cells; arrays of flip-flops", "[constraints]") {
    auto b = test::buildDesign("module top(input clk_a, input clk_b, input rst, input d, input [3:0] w, output q, output [3:0] y);\n"
                               "  reg s1, s2;\n"
                               "  reg [0:0] v_reg;\n"
                               "  reg [3:0] pipe [0:1];\n"
                               "  reg [3:0] mem [0:15];\n"
                               "  reg [3:0] rd;\n"
                               "  always @(posedge clk_b or posedge rst)\n"
                               "    if (rst) begin s1 <= 1'b1; s2 <= 1'b1; end else begin s1 <= 1'b0; s2 <= s1; end\n"
                               "  always @(posedge clk_a) begin v_reg <= d; pipe[0] <= w; pipe[1] <= pipe[0]; end\n"
                               "  always @(posedge clk_a) mem[w] <= pipe[1];\n"
                               "  always @(posedge clk_b) rd <= mem[w];\n"
                               "  assign q = s2 ^ v_reg[0];\n"
                               "  assign y = rd;\n"
                               "endmodule\n",
                               "top");
    graph::DesignView view(*b.design);
    DesignObjectResolver r(view);

    auto p = parse("set dest [get_cells s2_reg]\n"
                   "set pins [get_pins -of_objects $dest]\n"
                   "set dpin [get_pins -of_objects $dest -filter {REF_PIN_NAME == D}]\n"
                   "set net [get_nets -segments -of_objects $dpin]\n"
                   "set src_pins [get_pins -of_objects $net -filter {IS_LEAF && DIRECTION == OUT}]\n"
                   "set src [get_cells -of_objects $src_pins]\n"
                   "set pre [get_pins -of_objects [get_cells {s1_reg s2_reg}] -filter {IS_PRESET || IS_RESET}]\n"
                   "set loads [get_pins -of_objects [get_nets -of_objects [get_pins s1_reg/Q]] -filter {DIRECTION == IN}]\n"
                   "create_clock -name n[llength $pins]_[llength $src]_[llength $pre]_[llength $loads] -period 1\n"
                   "create_clock -name src_[lindex $src 0] -period 1\n"
                   "set v [get_cells v_reg_reg[0]]\n"
                   "set pp [get_cells pipe_reg[1][*]]\n"
                   "set mm [get_cells -quiet mem_reg*]\n"
                   "create_clock -name a[llength $v]_[llength $pp]_[llength $mm] -period 1\n",
                   r);
    CHECK(p.diags.empty());
    REQUIRE(p.set.clocks.size() == 3);
    CHECK(p.set.clocks[0].name == "n4_1_2_1"); // C D Q PRE; the source; two PRE pins; s2's D
    CHECK(p.set.clocks[1].name == "src_s1_reg");
    CHECK(p.set.clocks[2].name == "a1_1_0"); // [0:0] vector bit; pipeline element; a memory has no flip-flops

    auto pipe = r.cells("pipe_reg[1]", false, false);
    REQUIRE(pipe.size() == 1);
    CHECK(pipe[0].bits.size() == 4);
    auto dp = r.cellPins(pipe[0]);
    CHECK(std::ranges::count_if(dp, [](const Object& o) { return o.pin == "D"; }) == 1);

    // Unsupported properties and object types cannot produce a verified length.
    auto q = parse("set x [get_pins -of_objects [get_cells s2_reg] -filter {IS_FOO}]\n"
                   "set y [get_nets -of_objects [get_cells s2_reg]]\n"
                   "create_clock -name x[llength $x][llength $y] -period 1\n",
                   r);
    CHECK(q.countCode("CON-UNSUPPORTED-OPTION") == 2);
    CHECK(q.countCode("CON-TCL-DEFERRED-OPERAND") >= 1);
    CHECK(q.set.clocks.empty());
}

TEST_CASE("get_cells -regexp: the literal pre-check keeps every match", "[constraints]") {
    // corundum's scripts call get_cells -hier -regexp per instance: names without the
    // pattern's literal part are skipped before std::regex_match; the result is the same
    auto b = test::buildDesign("module m(input clk, input [3:0] d, output [3:0] q);\n"
                               "  reg rb_addr_reg, rb_di_reg, rb_we_reg, other_reg;\n"
                               "  reg [1:0] Sync_reg;\n"
                               "  always @(posedge clk) begin rb_addr_reg <= d[0]; rb_di_reg <= d[1]; rb_we_reg <= d[2];\n"
                               "    other_reg <= d[3]; Sync_reg <= d[1:0]; end\n"
                               "  assign q = {rb_addr_reg ^ rb_di_reg ^ rb_we_reg, other_reg, Sync_reg};\n"
                               "endmodule\n"
                               "module top(input clk, input [3:0] d, output [3:0] q0, output [3:0] q1);\n"
                               "  m u0 (.clk(clk), .d(d), .q(q0));\n"
                               "  m u1 (.clk(clk), .d(d), .q(q1));\n"
                               "endmodule\n",
                               "top");
    graph::DesignView view(*b.design);
    DesignObjectResolver r(view);
    // an alternative inside a group: the literal outside it is still required
    CHECK(r.cellsRegexp(".*/rb_(addr|di|we)_reg_reg", true, false).size() == 6);
    // an alternative at the top level: no literal is certain
    CHECK(r.cellsRegexp(".*/rb_di_reg_reg|u1/other_reg_reg", true, false).size() == 3);
    // an optional part (quantified group, quantified character)
    CHECK(r.cellsRegexp(".*/rb_we(_x)?_reg_reg", true, false).size() == 2);
    CHECK(r.cellsRegexp(".*/othe?r_reg_reg", true, false).size() == 2);
    // bits: the literal stops at the escaped bracket
    CHECK(r.cellsRegexp(".*/Sync_reg_reg\\[\\d+\\]", true, false).size() == 4);
    // -nocase: the literal is compared without case too
    CHECK(r.cellsRegexp(".*/sync_reg_reg\\[1\\]", true, true).size() == 2);
    // negative: nothing that lacks the literal
    CHECK(r.cellsRegexp(".*/rb_(addr|di)_xyz_reg", true, false).empty());
    CHECK(r.cellsRegexp(".*/sync_reg_reg\\[1\\]", true, false).empty()); // case matters without -nocase
}

TEST_CASE("Design resolver: an array written through a multiplexer is a memory, not flip-flops", "[constraints]") {
    // corundum queue_manager: several writes to queue_ram in one block (a mux of dynamic inserts)
    auto b = test::buildDesign("module top(input clk, input [1:0] a, input [1:0] b, input [7:0] d, input we, input wb,\n"
                               "           output reg [7:0] q, output reg [7:0] p);\n"
                               "  reg [7:0] mem [0:3];\n"
                               "  always @(posedge clk) begin\n"
                               "    if (we) mem[a] <= d;\n"
                               "    if (wb) mem[b] <= ~d;\n"
                               "    q <= mem[a];\n"
                               "  end\n"
                               // negative: written at constant indices only (a pipeline): flip-flops per element
                               "  reg [7:0] pipe [0:1];\n"
                               "  always @(posedge clk) begin pipe[0] <= d; pipe[1] <= pipe[0]; p <= pipe[1]; end\n"
                               "endmodule\n",
                               "top");
    graph::DesignView view(*b.design);
    DesignObjectResolver r(view);
    CHECK(r.cells("mem_reg*", false, false).empty());
    auto bits = [&](std::string_view pattern) {
        std::size_t n = 0;
        for (const auto& o : r.cells(pattern, false, false))
            n += o.bits.size();
        return n;
    };
    CHECK(bits("pipe_reg[1][*]") == 8);
    CHECK(bits("q_reg[*]") == 8);
}

TEST_CASE("get_cells -regexp: filters compare with regular expressions", "[constraints]") {
    auto b = test::buildDesign("module mii_phy_if(input clk, input d, output reg q);\n"
                               "  always @(posedge clk) q <= d;\n"
                               "endmodule\n"
                               "module top(input clk, input d, output q0);\n"
                               "  mii_phy_if u_phy (.clk(clk), .d(d), .q(q0));\n"
                               "endmodule\n",
                               "top");
    graph::DesignView view(*b.design);
    DesignObjectResolver r(view);
    auto p = parse("set a [get_cells -hier -regexp -filter {ORIG_REF_NAME =~ \"mii_phy_if(__\\w+__\\d+)?\"}]\n"
                   "set b [get_cells -hier -filter {REF_NAME =~ mii_*}]\n"
                   "set c [get_cells -quiet -hier -regexp -filter {REF_NAME =~ \"mii_*\"}]\n"
                   "create_clock -name r[llength $a][llength $b][llength $c] -period 1\n",
                   r);
    CHECK(p.diags.empty());
    REQUIRE(p.set.clocks.size() == 1);
    CHECK(p.set.clocks[0].name == "r110"); // glob without -regexp; "mii_*" as a regex needs "mii" + underscores
    // negative: a malformed regular expression in a filter
    auto q = parse("set a [get_cells -hier -regexp -filter {REF_NAME =~ \"(\"}]\n", r);
    CHECK(q.countCode("CON-PARSE") == 1);
}

TEST_CASE("Tcl procedures: arguments, defaults, args, return, global, local scope", "[constraints]") {
    FakeResolver r;
    auto p = parse("set base 2\n"
                   "proc mk {name {period 10} args} {\n"
                   "    global base\n"
                   "    set local [expr {$period * $base}]\n"
                   "    create_clock -name $name -period $local\n"
                   "    return [llength $args]\n"
                   "}\n"
                   "proc twice {x} { return [expr {$x * 2}]; create_clock -name never -period 1 }\n"
                   "proc first {l} { foreach e $l { if {$e > 1} { return $e } }; return none }\n"
                   "set n [mk a]\n"
                   "set m [mk b 3 x y z]\n"
                   "create_clock -name n${n}_m${m}_t[twice 4]_f[first {1 5 7}]_g[first {0}] -period 1\n"
                   "create_clock -name local_[info_exists_local] -period 1\n",
                   r);
    // 'info_exists_local' is unknown: reported, the rest runs
    CHECK(p.countCode("CON-UNKNOWN-COMMAND") == 0); // [x] with an unknown command stays literal text
    std::vector<std::string> names;
    for (const auto& c : p.set.clocks)
        names.push_back(c.name);
    REQUIRE(names.size() == 4);
    CHECK(names[0] == "a");
    CHECK(p.set.clocks[0].periodNs == 20.0);
    CHECK(p.set.clocks[1].periodNs == 6.0);
    CHECK(names[2] == "n0_m3_t8_f5_gnone");
    CHECK(p.set.clocks[0].loc.line == 5); // diagnostics and locations inside the body keep their line

    // negative: wrong argument counts, runaway recursion, a local variable does not leak
    auto q = parse("proc one {x} { set inner 1 }\n"
                   "one\n"
                   "one 1 2\n"
                   "one 1\n"
                   "proc rec {} { rec }\n"
                   "rec\n"
                   "set y $inner\n",
                   r);
    CHECK(q.countCode("CON-PARSE") == 4); // two argument errors, nesting limit, undefined variable
}

TEST_CASE("Tcl source: relative to the sourcing file, then the configured directories", "[constraints]") {
    test::TempDir dir;
    dir.write("lib/syn/clocks.sdc", "proc constrain_clk {name} { create_clock -name $name -period 8 }\n"
                                    "return\n"
                                    "create_clock -name after_return -period 1\n");
    dir.write("lib/syn/more.sdc", "create_clock -name more -period 4\n");
    const auto top = dir.write("proj/fpga.sdc", "source ../lib/syn/clocks.sdc\n"
                                                "source syn/more.sdc\n" // only via the configured directory
                                                "source missing.sdc\n"
                                                "constrain_clk core\n");
    FakeResolver r;
    ConstraintSet set;
    CollectingDiagnosticSink sink;
    {
        SdcReader reader(r, set, sink, {{dir.path() / "lib"}});
        CHECK(reader.readFile(top));
        // a later file sees the procedures of an earlier one
        reader.parse("constrain_clk second\n", "second.sdc");
    }
    const auto diags = sink.take();
    for (const auto& d : diags)
        UNSCOPED_INFO(format(d));
    std::vector<std::string> names;
    for (const auto& c : set.clocks)
        names.push_back(c.name);
    CHECK(names == std::vector<std::string>{"more", "core", "second"});
    CHECK(std::ranges::count_if(diags, [](const Diagnostic& d) {
              return d.code == "CON-OPEN" && d.message.find("tclSourceDirs") != std::string::npos;
          }) == 1);
    CHECK(set.files.size() == 3); // the top file and the two sourced ones
    // negative: a separate reader does not know the procedure
    auto p = parse("constrain_clk x\n", r);
    CHECK(p.countCode("CON-UNKNOWN-COMMAND") == 1);
}

TEST_CASE("Unresolved Tcl commands cannot supply constraint operands or loop lists", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"(
set instances [array names cache]
foreach instance $instances { create_clock -name guessed_instance -period 1 }
set missing [unknown_value]
if {[info exists missing]} { create_clock -name guessed_definition -period 1 }
if {[get_vendor_value flag; set fallback {}] eq ""} { create_clock -name guessed_condition -period 1 }
if {[llength [all_registers]] == 0} { create_clock -name guessed_collection -period 1 }
set ::steps 0
proc try_vendor {} {
    foreach i {1 2 3} {
        incr ::steps
        vendor_loop_query $i
        create_clock -name guessed_loop -period 1
    }
    create_clock -name guessed_after_loop -period 1
}
set vendor [try_vendor]
set ::tail 0
create_clock -name "prefix_[vendor_suffix 1][set ::tail 1]" -period 1
set_clock_groups -quiet -logically_exclusive -name [vendor_label clk] -group a -group b
if {$::steps == 1 && $::tail == 0} { create_clock -name independent -period 8 }
create_clock -name bus[3] -period 4
create_clock -name {[literal label]} -period 2
)", r);
    std::vector<std::string> names;
    for (const auto& clock : p.set.clocks)
        names.push_back(clock.name);
    CHECK(names == std::vector<std::string>{"independent", "bus[3]", "[literal label]"});
    CHECK(p.set.groups.empty());
#if defined(__APPLE__)
    CHECK(p.countCode("CON-TCL-DEFERRED-COMMAND") == 6);
    CHECK(p.countCode("CON-TCL-DEFERRED-VALUE") == 2);
#else
    CHECK(p.countCode("CON-TCL-DEFERRED-COMMAND") == 7);
#endif
    CHECK(p.countCode("CON-TCL-DEFERRED-CONDITION") == 2);
}

TEST_CASE("Tcl command brackets respect quoted data, braces and nested commands", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"(
set literal [list "]
create_clock -name injected -period 1
#"]
set delimiter [set item {]}]
set quoted "[set item "]"]"
set escaped [set item \]]
set {key]} present
set variable [set item ${key]}]
set comment [
    # This ] belongs to the comment.
    set inside [set nested "]"]
]
if {$delimiter eq "]" && $quoted eq "]" && $escaped eq "]" && $variable eq "present" && $comment eq "]"} {
    create_clock -name balanced -period 8
}
if {"[set item "]"]" eq "]"} { create_clock -name expression -period 4 }
create_clock -name bus[3] -period 2
)", r);
    CHECK(p.diags.empty());
    std::vector<std::string> names;
    for (const auto& clock : p.set.clocks)
        names.push_back(clock.name);
    CHECK(names == std::vector<std::string>{"balanced", "expression", "bus[3]"});
}

TEST_CASE("Tcl bracket comments and continuations retain inner command line numbers", "[constraints]") {
    FakeResolver r;
    const auto p = parse("set value [\n"                                   // 1
                         "  # close ] in comment \\\n"                    // 2
                         "    continued ] comment\n"                     // 3
                         "  set previous \\\n"                           // 4
                         "    known\n"                                   // 5
                         "  unknown_vendor_query value; set guessed 1\n" // 6
                         "]\n"                                            // 7
                         "if {[info exists value]} { create_clock -name guessed -period 1 }\n"
                         "create_clock -name independent -period 8\n",
                         r);
    REQUIRE(p.set.clocks.size() == 1);
    CHECK(p.set.clocks.front().name == "independent");
    REQUIRE(p.diags.size() == 1);
    CHECK(p.diags.front().code == "CON-TCL-DEFERRED-COMMAND");
    CHECK(p.diags.front().location.line == 6);

    const auto neighbor = parse("set value [\n"
                                "  # A pair of backslashes does not continue this comment. \\\\\n"
                                "  set marker 1\n"
                                "]\n"
                                "if {$value eq \"1\"} { create_clock -name after_comment -period 5 }\n",
                                r);
    CHECK(neighbor.diags.empty());
    REQUIRE(neighbor.set.clocks.size() == 1);
    CHECK(neighbor.set.clocks.front().name == "after_comment");
}

TEST_CASE("Invalid Tcl substitutions abort their script and consuming expressions and procedures", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"(
if {[set key 1 extra] eq ""} { create_clock -name wrong_empty -period 1 }
set captured [if {1 / 0} {set key 0}; create_clock -name wrong_sequence -period 1; set key 1]
if {[info exists captured]} { create_clock -name wrong_binding -period 1 }
if {[set key 1 extra] eq [create_clock -name wrong_operand -period 1]} {}
proc select_clock {value} { create_clock -name wrong_body -period 1 }
select_clock [set key 1 extra]
if {[set text {}] eq "" && (1 || [set key 1 extra])} { create_clock -name independent -period 8 }
)", r);
    REQUIRE(p.set.clocks.size() == 1);
    CHECK(p.set.clocks.front().name == "independent");
    CHECK(p.countCode("CON-PARSE") == 4);
    CHECK(p.diags.front().location.line == 2);
}

TEST_CASE("Tcl indexed variables preserve index words, substitutions and global bindings", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"tcl(
set delay(CK) 10
set keys(mode) CK
set index mode
set {delay(odd] key)} 8
set {delay(close)key)} 7
set {delay(quote"key)} 6
set lookup [set v $delay(odd] key)]
set quoted "$delay(quote"key)"
set escaped $delay(close\)key)
set ::policy(space::key) 1
proc enabled {} {global policy; return $policy(space::key)}
if {$lookup == 8 && $quoted == 6 && $escaped == 7 && [enabled] && $delay($keys($index)) == 10} {
    create_clock -name precise -period $delay([set key CK])
}
set local(b::c) 9
proc separate {} {
    set local(b::c) 4
    return $local(b::c)
}
if {[separate] == 4} { create_clock -name local -period $local(b::c) }
)tcl", r);
    CHECK(p.diags.empty());
    REQUIRE(p.set.clocks.size() == 2);
    CHECK(p.set.clocks[0].name == "precise");
    CHECK(p.set.clocks[0].periodNs == 10.0);
    CHECK(p.set.clocks[1].name == "local");
    CHECK(p.set.clocks[1].periodNs == 9.0);
}

TEST_CASE("Tcl indexed variable errors preserve scalar and array values", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"tcl(
set policy verified
if {"$policy(mode)" eq "verified(mode)"} {create_clock -name wrong_read -period 1}
if {[set policy(mode) 1]} {create_clock -name wrong_write -period 1}
set delay(CK) 10
set delay 2
incr policy(mode)
lappend delay 2
set key CC
if {$delay($key)} {create_clock -name missing_index -period 1}
if {$policy eq "verified" && (1 || $missing([set used 1])) && ![info exists used]} {
    create_clock -name retained -period $delay(CK)
}
)tcl", r);
    REQUIRE(p.set.clocks.size() == 1);
    CHECK(p.set.clocks.front().name == "retained");
    CHECK(p.set.clocks.front().periodNs == 10.0);
    CHECK(p.countCode("CON-PARSE") == 6);
    CHECK(std::ranges::any_of(p.diags, [](const Diagnostic& d) {
        return d.message.find("undefined variable '$delay(CC)'") != std::string::npos;
    }));
}

TEST_CASE("Tcl completions unwind substitutions and only the intended loop or procedure", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"tcl(
proc early {} {
    if {[return caught] eq "caught"} {create_clock -name wrong_if -period 1}
}
proc inner {} {return -level 2 nested}
proc outer {} {
    inner
    create_clock -name wrong_level -period 1
}
proc level_zero {} {
    return -level 0 intermediate
    return final
}
proc stop {} {return -code break}
proc skip {} {return -code continue}
foreach item {1 2} {stop; create_clock -name wrong_break -period 1}
foreach item {1 2} {skip; create_clock -name wrong_continue -period 1}
foreach item {1} {set wrong_assignment [break]}
set iterations 0
for {} {1} {break} {incr iterations}
if {[early] eq "caught" && [outer] eq "nested" && [level_zero] eq "final" &&
    ![info exists wrong_assignment] && $iterations == 1} {create_clock -name preserved -period 8}
)tcl", r);
    CHECK(p.diags.empty());
    REQUIRE(p.set.clocks.size() == 1);
    CHECK(p.set.clocks[0].name == "preserved");
}

TEST_CASE("Tcl script errors preserve the origin and stop the active constraint file", "[constraints]") {
    test::TempDir dir;
    const auto child = dir.write("child.sdc", "return -code error halted\ncreate_clock -name wrong_child -period 1\n");
    const auto root = dir.write("root.sdc", "if {[source child.sdc] eq \"halted\"} {create_clock -name wrong_if -period 1}\n"
                                          "create_clock -name wrong_after -period 1\n");
    const auto next = dir.write("next.sdc", "create_clock -name independent -period 8\n");
    FakeResolver r;
    ConstraintSet constraints;
    CollectingDiagnosticSink sink;
    SdcReader reader(r, constraints, sink);
    REQUIRE(reader.readFile(root));
    REQUIRE(reader.readFile(next));
    REQUIRE(constraints.clocks.size() == 1);
    CHECK(constraints.clocks.front().name == "independent");
    const auto diagnostics = sink.take();
    REQUIRE(diagnostics.size() == 1);
    CHECK(diagnostics.front().code == "CON-TCL-SCRIPT-ERROR");
    CHECK(diagnostics.front().message == "halted");
    CHECK(std::filesystem::path(diagnostics.front().location.file).filename() == child.filename());
    CHECK(diagnostics.front().location.line == 1);
}

TEST_CASE("Tcl catch preserves concrete completion codes, results and rethrows", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"tcl(
proc rethrow {} {
    catch {error halted} result options
    return -options "$options" $result
    create_clock -name unreachable -period 1
}
set code [catch {rethrow} message]
set returned [catch {return done} payload options]
set stopped [catch {break}]
set skipped [catch {continue}]
unset -nocomplain removed
set missing [catch {set removed} problem]
set nesting [catch {catch {error inner} inside} outside]
if {$code == 1 && $message eq "halted" && [info exists ::errorCode] && [info exists ::errorInfo] &&
    $returned == 2 && $payload eq "done" &&
    [info exists options] && $stopped == 3 && $skipped == 4 && $missing == 1 &&
    [string match {*no such variable} $problem] && $nesting == 0 && $outside == 1 && $inside eq "inner"} {
    create_clock -name recovered -period 8
}
)tcl", r);
#if defined(__APPLE__)
    CHECK(p.diags.empty());
    REQUIRE(p.set.clocks.size() == 1);
    CHECK(p.set.clocks[0].name == "recovered");
#else
    CHECK(p.countCode("CON-TCL-DEFERRED-COMMAND") == 1); // string match uses native Tcl on macOS
#endif
}

TEST_CASE("Tcl catch defers external operations and preserves option dictionary uncertainty", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"tcl(
set code [catch {vendor_status arg; create_clock -name guessed_body -period 1} result options]
if {$code == 0 || $code == 1} {create_clock -name guessed_branch -period 1}
set rc [catch {error handled} message opaque]
if {$opaque ne ""} {create_clock -name guessed_options -period 1}
if {[info exists code] && [info exists result] && [info exists options] && $rc == 1 && $message eq "handled"} {
    create_clock -name independent -period 8
}
)tcl", r);
    REQUIRE(p.set.clocks.size() == 1);
    CHECK(p.set.clocks[0].name == "independent");
    CHECK(p.countCode("CON-TCL-DEFERRED-COMMAND") == 1);
    CHECK(p.countCode("CON-TCL-DEFERRED-CONDITION") == 2);
    CHECK(p.countCode("CON-TCL-SCRIPT-ERROR") == 0);
}

#if defined(__APPLE__)
TEST_CASE("Tcl expansion passes resolved options and typed operands without a second substitution", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"tcl(
proc make_clock {args} {create_clock {*}$args}
set opts {-name typed -period 5}
lappend opts [get_ports clk]
make_clock {*}$opts
proc literal {word} {
    if {$word eq {[set touched 1]} && ![info exists touched]} {
        create_clock -name safeguarded -period 7
    }
}
literal {*}{ {[set touched 1]} }
if {[llength [list {*}"{A] B} C"]] == 2} {create_clock -name quoted -period 8}
set empty {}
if {[set first previous; {*}{}] eq "previous" && [set first previous; {*}$empty] eq ""} {
    {*}{create_clock -name empty_expansion -period 9}
}
if {1} {*}{then {create_clock -name keyword -period 10}}
)tcl", r);
    CHECK(p.diags.empty());
    REQUIRE(p.set.clocks.size() == 5);
    CHECK(p.set.clocks[0].name == "typed");
    CHECK(p.set.clocks[0].periodNs == 5.0);
    CHECK(p.set.clocks[0].sources.size() == 1);
    CHECK(p.set.clocks[1].name == "safeguarded");
    CHECK(p.set.clocks[2].name == "quoted");
    CHECK(p.set.clocks[3].name == "empty_expansion");
    CHECK(p.set.clocks[4].name == "keyword");
}

TEST_CASE("Tcl expansions consume empty words and defer unknown collections", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"tcl(
create_clock -name valid -period 6 [get_ports clk]
proc check_args {args} {if {[llength $args] == 2} {create_clock -name extra_word -period 1}}
check_args {*}{}
if {[catch {check_args {*}[get_clocks valid]} rc] == 1} {create_clock -name guessed -period 1}
set bad "\{open"
if {[catch {check_args {*}$bad} message] == 1 && $message eq "unmatched open brace in list"} {
    create_clock -name validated -period 8
}
)tcl", r);
    REQUIRE(p.set.clocks.size() == 2);
    CHECK(p.set.clocks[0].name == "valid");
    CHECK(p.set.clocks[1].name == "validated");
    CHECK(p.countCode("CON-TCL-DEFERRED-VALUE") == 2);
    CHECK(p.countCode("CON-TCL-DEFERRED-CONDITION") == 1);
}

TEST_CASE("Tcl switch evaluates only the selected body and preserves its result", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"tcl(
set choice [switch -glob -nocase -- PORT-a {
    port-* -
    alternate {set hit selected}
    port-a {error wrong_order}
    default {error wrong_default}
}]
set default_pattern [switch default {default {list literal} other {error unreachable}}]
set no_match [switch value {other {error unreachable}}]
set dash [switch -path {-path {list accepted}}]
set regex [switch -regexp -matchvar matches -indexvar indices lane7 {
    {^lane([0-9]+)$} {set observed "$matches/$indices"}
    default {error wrong_regexp}
}]
switch -regexp -matchvar matches -indexvar indices -- missed {other {error unreachable}}
set plan [switch actual actual {list -name switched -period 9 [get_ports clk]}]
proc mode {} {switch enabled {enabled {return current}}; return old}
foreach item {start stop ignored} {
    switch $item {start {continue} stop {break} default {error unreachable}}
    error unreachable
}
if {$choice eq "selected" && $default_pattern eq "literal" && $no_match eq "" &&
    $dash eq "accepted" && $regex eq "lane7 7/{0 5} {4 5}" && $matches eq "lane7 7" &&
    [mode] eq "current"} {
    create_clock {*}$plan
}
switch -regexp -matchvar matches -indexvar indices -- missed {default {set picked 1}}
if {$picked == 1 && $matches eq "" && $indices eq ""} {create_clock -name fallback -period 8}
)tcl", r);
    CHECK(p.diags.empty());
    REQUIRE(p.set.clocks.size() == 2);
    CHECK(p.set.clocks[0].name == "switched");
    CHECK(p.set.clocks[0].periodNs == 9.0);
    CHECK(p.set.clocks[0].sources.size() == 1);
    CHECK(p.set.clocks[1].name == "fallback");

    const auto groupedLocation = parse(R"tcl(switch valid {
    "quoted key" {error unreachable}
    escaped\ key {error unreachable}
    valid {
        create_clock -name located -period 6
    }
}
)tcl", r);
    REQUIRE(groupedLocation.set.clocks.size() == 1);
    CHECK(groupedLocation.set.clocks[0].loc.line == 5);
}

TEST_CASE("Tcl switch errors are catchable and cannot run a body on invalid input", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"tcl(
set scalar text
set shape [catch {switch ok {ok {error wrong_body} missing}} shape_message]
set fallthrough [catch {switch ok {ok {error wrong_body} other -}} fallthrough_message]
set regexp [catch {switch -regexp -- x {{[} {error wrong_body}}} invalid_regex]
set write [catch {switch -regexp -matchvar scalar(a) -- x {x {error wrong_body}}} write_message]
set inside [catch {switch ok {ok {error selected}}} inside_message]
if {$shape == 1 && $shape_message eq "extra switch pattern with no body" &&
    $fallthrough == 1 && [string match {*for pattern "other"} $fallthrough_message] &&
    $regexp == 1 && [string match {couldn't compile regular expression pattern:*} $invalid_regex] &&
    $write == 1 && $write_message eq {can't set "scalar(a)": variable isn't array} &&
    $inside == 1 && $inside_message eq "selected"} {create_clock -name recovered -period 7}
switch ok {ok {create_clock -name wrong_arm -period 1} missing}
create_clock -name wrong_after_error -period 1
)tcl", r);
    REQUIRE(p.set.clocks.size() == 1);
    CHECK(p.set.clocks[0].name == "recovered");
    REQUIRE(p.diags.size() == 1);
    CHECK(p.diags[0].code == "CON-TCL-SCRIPT-ERROR");
    CHECK(p.diags[0].message == "extra switch pattern with no body");
}

TEST_CASE("An unresolved Tcl switch stops its caller and invalidates stale Tcl state", "[constraints]") {
    test::TempDir dir;
    const auto child = dir.write("child.sdc", "switch [vendor_mode] {chosen {set ::mode changed}}\n");
    const auto root = dir.write("root.sdc", "set mode old\n"
                                          "proc cached {} {create_clock -name stale_proc -period 1}\n"
                                          "catch {source child.sdc}\n"
                                          "if {$mode eq \"old\"} {create_clock -name stale_branch -period 1}\n");
    const auto next = dir.write("next.sdc", "if {[info exists mode]} {create_clock -name stale_value -period 1}\n"
                                          "if {![info exists mode]} {create_clock -name guessed_absence -period 1}\n"
                                          "if {[catch {catch {set x 0} mode}] == 1} {"
                                          "create_clock -name guessed_error -period 1}\n"
                                          "cached\n"
                                          "create_clock -name independent -period 8\n");
    FakeResolver r;
    ConstraintSet constraints;
    CollectingDiagnosticSink sink;
    SdcReader reader(r, constraints, sink);
    REQUIRE(reader.readFile(root));
    REQUIRE(reader.readFile(next));
    REQUIRE(constraints.clocks.size() == 1);
    CHECK(constraints.clocks[0].name == "independent");
    const auto diagnostics = sink.take();
    const auto unresolved = std::ranges::find(diagnostics, "CON-TCL-DEFERRED-CONDITION", &Diagnostic::code);
    REQUIRE(unresolved != diagnostics.end());
    CHECK(std::filesystem::path(unresolved->location.file).filename() == child.filename());
    CHECK(unresolved->location.line == 1);
}
#endif

TEST_CASE("Tcl existence follows scalar bindings through procedure scope and unset", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"(
set ::flag {}
if {![info exists flag] || [info exists absent]} { create_clock -name wrong_root -period 1 }
proc check {} {
    if {[info exists flag]} { create_clock -name leaked_global -period 1 }
    if {[info exists ::flag]} { create_clock -name explicit_root -period 4 }
    global ::flag
    set name flag
    if {[info exists $name]} { create_clock -name linked_root -period 8 }
    unset -nocomplain flag never_set
    if {![info exists flag] && ![info exists ::flag]} { create_clock -name removed -period 16 }
    set flag recreated
}
check
if {[info exists flag] && $::flag eq "recreated" && ![info exists name]} {
    create_clock -name recreated -period 32
}
set -nocomplain true
unset -- -nocomplain
set listvar stale
lappend listvar [unset listvar] kept
if {![info exists -nocomplain] && [llength $listvar] == 2} {
    create_clock -name append_after_unset -period 64
}
)", r);
    CHECK(p.diags.empty());
    std::vector<std::string> names;
    for (const auto& clock : p.set.clocks)
        names.push_back(clock.name);
    CHECK(names == std::vector<std::string>{"explicit_root", "linked_root", "removed", "recreated",
                                           "append_after_unset"});
}

TEST_CASE("Tcl existence preserves failed mutations and defers unmodeled state", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"(
incr absent nope
set preserved 8
set preserved [set missing]
set never_defined [expr {1 +}]
info exists
unset also_missing
set array(k) 1
if {![info exists array]} { create_clock -name guessed_array -period 1 }
if {![info exists ::env(UNSPECIFIED_TOOL_OPTION)]} { create_clock -name guessed_env -period 1 }
if {![info exists absent] && ![info exists never_defined] && [info exists preserved]} {
    create_clock -name kept -period $preserved
}
)", r);
    REQUIRE(p.set.clocks.size() == 1);
    CHECK(p.set.clocks[0].name == "kept");
    CHECK(p.set.clocks[0].periodNs == 8.0);
    CHECK(p.countCode("CON-PARSE") == 5);
    CHECK(p.countCode("CON-TCL-DEFERRED-VALUE") == 1);
    CHECK(p.countCode("CON-TCL-DEFERRED-CONDITION") == 1);
}

#if defined(__APPLE__)
TEST_CASE("Tcl arrays load quoted key/value lists and preserve their scoped lifecycle", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"tcl(
array set ::db {"inst 0" {ck_pins {verified CK} period 10 stale_test safe}}
set ::pins(stale) 1
proc load {} {
    global db pins
    set local(keep) 8
    foreach inst [array names db -exact {inst 0}] {
        if {[info exists pins]} { unset pins }
        array set pins $db($inst)
    }
    if {$pins(ck_pins) eq "verified CK" && ![info exists pins(stale)] && [array size pins] == 3} {
        create_clock -name reconstructed -period $pins(period)
    }
    array unset pins st*
    array unset pins ck*
    if {[array get pins] eq "period 10" && $local(keep) == 8} {
        create_clock -name retained -period $local(keep)
    }
    unset pins(period)
    if {[array exists pins] && [info exists pins] && [array names pins] eq "" && [array size pins] == 0} {
        create_clock -name empty -period 7
    }
    unset pins
    if {![array exists pins] && ![info exists pins(period)]} {
        create_clock -name removed -period 6
    }
}
load
unset -nocomplain absent
if {![array exists absent] && [array names absent] eq ""} {
    create_clock -name explicitly_absent -period 11
}
array set selected {mode old mode new backup ignored}
foreach key [array names selected -regexp {^mo}] {
    if {$selected($key) eq "new"} {create_clock -name matched -period 5}
}
)tcl", r);
    CHECK(p.diags.empty());
    std::vector<std::string> names;
    for (const auto& clock : p.set.clocks)
        names.push_back(clock.name);
    CHECK(names == std::vector<std::string>{"reconstructed", "retained", "empty", "removed",
                                           "explicitly_absent", "matched"});
}

TEST_CASE("Tcl array uncertainty and invalid lists do not change constraint state", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"tcl(
array set values {preserved 10 other 5}
if {[array set values {preserved 2 malformed}] eq ""} {create_clock -name invalid -period 1}
if {[array set values {preserved "unclosed}] eq ""} {create_clock -name malformed -period 1}
if {[lindex [array names values] 0] eq "other"} {create_clock -name arbitrary -period 1}
if {[array names vendor_db] eq ""} {create_clock -name guessed -period 1}
set scalar 2
if {[array set scalar {called 3}] eq ""} {create_clock -name scalar -period 1}
if {$values(preserved) == 10 && [array size values] == 2 && $scalar == 2} {
    create_clock -name preserved -period $values(preserved)
}
)tcl", r);
    REQUIRE(p.set.clocks.size() == 1);
    CHECK(p.set.clocks[0].name == "preserved");
    CHECK(p.set.clocks[0].periodNs == 10.0);
    CHECK(p.countCode("CON-PARSE") == 3);
    CHECK(p.countCode("CON-TCL-DEFERRED-VALUE") == 2);
}

TEST_CASE("Tcl text and list operations preserve literal elements and nested indices", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"tcl(
set first "\"left"
set names [list $first {second part}]
set seen 0
foreach name $names { incr seen }
set nested [lindex {{first second} {third fourth}} {1 0}]
if {$seen == 2 && [llength $names] == 2 && [lindex $names 0] eq $first && $nested eq "third"} {
    create_clock -name quoted_list -period 10
}
if {[join {"A B" C} /] eq "A B/C" && [concat "  A " " B  "] eq "A B"} {
    create_clock -name joined -period 8
}
if {[string length {éà}] == 2 && [string compare -nocase Quartus_STA quartus_sta] == 0 &&
    [string equal [string map {| |*:} {core|ddr}] {core|*:ddr}] && [string match {q*} quartus_sta]} {
    create_clock -name text -period 6
}
)tcl", r);
    CHECK(p.diags.empty());
    std::vector<std::string> names;
    for (const auto& clock : p.set.clocks)
        names.push_back(clock.name);
    CHECK(names == std::vector<std::string>{"quoted_list", "joined", "text"});
}

TEST_CASE("Tcl list errors and quoted words do not drive spurious constraints", "[constraints]") {
    FakeResolver r;
    const auto p = parse(R"tcl(
set bad "\{open"
if {[llength $bad] == 1} { create_clock -name malformed -period 1 }
if {[llength one extra] == 1} { create_clock -name arity -period 1 }
foreach pin $bad { create_clock -name guessed_pin -period 1 }
set seen 0
foreach name {"A B"} { incr seen }
if {[llength {"A B"}] == 2 || $seen == 2} { create_clock -name miscounted -period 1 }
if {[lindex {{first second} {third fourth}} 1 0] eq "third fourth"} {
    create_clock -name wrong_index -period 1
}
if {[join [vendor_text flag]] eq ""} { create_clock -name unresolved -period 1 }
if {$seen == 1} { create_clock -name retained -period 8 }
)tcl", r);
    REQUIRE(p.set.clocks.size() == 1);
    CHECK(p.set.clocks.front().name == "retained");
    CHECK(p.countCode("CON-PARSE") == 3);
    CHECK(p.countCode("CON-TCL-DEFERRED-COMMAND") == 1);
}
#endif

TEST_CASE("Constraint imports detect active cycles and allow later imports", "[constraints]") {
    test::TempDir dir;
    dir.write("scripts/inner.xdc", "read_xdc -quiet .././root.xdc\n"
                                   "create_clock -name inner_done -period 10\n");
    dir.write("helpers.xdc", "incr imports\n"
                             "proc reload_helpers {} { global imports; source helpers.xdc }\n");
    const auto root = dir.write("root.xdc", "set imports 0\n"
                                            "source scripts/inner.xdc\n"
                                            "read_xdc helpers.xdc\n"
                                            "reload_helpers\n"
                                            "source ./helpers.xdc\n"
                                            "create_clock -name loaded_${imports} -period 10\n");
    FakeResolver r;
    ConstraintSet set;
    CollectingDiagnosticSink sink;
    SdcReader reader(r, set, sink);
    REQUIRE(reader.readFile(root));
    REQUIRE(set.clocks.size() == 2);
    CHECK(set.clocks[0].name == "inner_done");
    CHECK(set.clocks[1].name == "loaded_3");
    CHECK(set.files.size() == 5);
    const auto diags = sink.take();
    REQUIRE(diags.size() == 1);
    CHECK(diags[0].code == "CON-INCLUDE-CYCLE");
    CHECK(diags[0].severity == Severity::Error);
    CHECK(fromUtf8(diags[0].location.file).filename() == "inner.xdc");
    CHECK(diags[0].location.line == 1);
    REQUIRE(diags[0].notes.size() == 3);
    CHECK(diags[0].notes.front() == diags[0].notes.back());
    CHECK(fromUtf8(diags[0].notes[1]).filename() == "inner.xdc");
}

TEST_CASE("Tcl source validates its operands and respects script boundaries", "[constraints]") {
    test::TempDir dir;
    dir.write("rejected.sdc", "create_clock -name guessed -period 1\n");
    dir.write("with space.sdc", "\xEF\xBB\xBF" "create_clock -name continued \\\r\n"
                              " -period 8\rcreate_clock -name bare_cr -period 4\r\n"
                              "\x1A" "create_clock -name beyond_eof -period 1\n\xFF");
    dir.write("bad bytes.sdc", "# invalid UTF-8: \xFF\ncreate_clock -name bad_bytes -period 1\n");
    const auto top = dir.write("top.sdc", R"(
set blank {}
if {[source absent.sdc rejected.sdc; set blank] eq ""} {
    create_clock -name guessed_condition -period 1
}
source -encoding utf-8
set option -encoding
source -notrace $option utf-8 {with space.sdc}
source -encoding utf-8 {bad bytes.sdc}
create_clock -name later -period 1
)");
    FakeResolver r;
    ConstraintSet set;
    CollectingDiagnosticSink sink;
    SdcReader reader(r, set, sink);
    REQUIRE(reader.readFile(top));
    REQUIRE(set.clocks.size() == 3);
    CHECK(set.clocks[0].name == "continued");
    CHECK(set.clocks[0].periodNs == 8.0);
    CHECK(set.clocks[1].name == "bare_cr");
    CHECK(set.clocks[1].loc.line == 3);
    CHECK(set.clocks[2].name == "later");
    CHECK(set.files.size() == 3); // failed decoding still protects a read constraint file
    CHECK(std::ranges::count(sink.diagnostics(), std::string("CON-PARSE"), &Diagnostic::code) == 2);
    CHECK(std::ranges::count(sink.diagnostics(), std::string("CON-SOURCE-ENCODING"), &Diagnostic::code) == 1);
}

#if defined(__APPLE__)
TEST_CASE("Tcl path queries use the active script across procedure calls and nested sources", "[constraints]") {
    test::TempDir dir;
    dir.write("definitions/procedures.tcl", R"(
proc load_clocks {name} {
    source [file join ignored [file dirname [info script]] {约束 space} $name]
}
)");
    dir.write("约束 space/core ; clocks.sdc", R"(
if {[file tail [info script]] eq "core ; clocks.sdc"} {
    create_clock -name core -period 8
}
source [file join [file dirname [info script]] local.sdc]
)");
    dir.write("约束 space/local.sdc", "create_clock -name nested -period 4\n");
    const auto top = dir.write("root.sdc", R"(
if {[file tail [info script]] eq "root.sdc"} {
    source [file join [file dirname [info script]] definitions procedures.tcl]
}
load_clocks {core ; clocks.sdc}
set absolute [file normalize {约束 space/local.sdc}]
if {$absolute eq [file join [file dirname [info script]] {约束 space/local.sdc}]} {
    create_clock -name restored -period 16
}
)");
    FakeResolver r;
    ConstraintSet set;
    CollectingDiagnosticSink sink;
    SdcReader reader(r, set, sink);
    REQUIRE(reader.readFile(top));
    for (const auto& diagnostic : sink.diagnostics())
        UNSCOPED_INFO(format(diagnostic));
    CHECK(sink.diagnostics().empty());
    CHECK(set.files.size() == 4);
    REQUIRE(set.clocks.size() == 3);
    CHECK(set.clocks[0].name == "core");
    CHECK(set.clocks[1].name == "nested");
    CHECK(set.clocks[2].name == "restored");
}

TEST_CASE("Tcl file operations outside path queries cannot supply a constraint value", "[constraints]") {
    test::TempDir dir;
    const auto sentinel = dir.write("existing.sdc", "");
    const auto top = dir.write("root.sdc", R"(
if {[file delete [file join [file dirname [info script]] existing.sdc]] eq ""} {
    create_clock -name guessed -period 1
}
file dirname first second
info script replace.sdc
create_clock -name independent -period 8
)");
    FakeResolver r;
    ConstraintSet set;
    CollectingDiagnosticSink sink;
    SdcReader reader(r, set, sink);
    REQUIRE(reader.readFile(top));
    CHECK(std::filesystem::exists(sentinel));
    REQUIRE(set.clocks.size() == 1);
    CHECK(set.clocks[0].name == "independent");
    CHECK(std::ranges::count(sink.diagnostics(), std::string("CON-PARSE"), &Diagnostic::code) == 2);
    CHECK(std::ranges::count_if(sink.diagnostics(), isUnresolvedTclConstraint) == 2);
}

TEST_CASE("Tcl source decodes native explicit encodings to UTF-8", "[constraints]") {
    test::TempDir dir;
    // Go past the converter's output buffer before reading the encoded condition.
    std::string japanese = "#" + std::string(9000, ' ') + "\n";
    japanese += "if {$expected eq \"\x83\x65\x83\x58\x83\x67\"} { create_clock -name japanese -period 8 }\n";
    dir.write("shiftjis.sdc", japanese);
    const std::u16string_view units = u"\uFEFFif {$emoji eq \"\U0001F600\"} { create_clock -name unicode -period 5 }\n";
    dir.write("unicode.sdc", std::string(reinterpret_cast<const char*>(units.data()), units.size() * sizeof(char16_t)));
    const auto top = dir.write("top.sdc", "set expected {テスト}\nset emoji {😀}\n"
                                        "source -encoding shiftjis shiftjis.sdc\n"
                                        "source -encoding unicode unicode.sdc\n"
                                        "source -encoding unknown-test-encoding shiftjis.sdc\n");
    FakeResolver r;
    ConstraintSet set;
    CollectingDiagnosticSink sink;
    SdcReader reader(r, set, sink);
    REQUIRE(reader.readFile(top));
    REQUIRE(set.clocks.size() == 2);
    CHECK(set.clocks[0].name == "japanese");
    CHECK(set.clocks[0].loc.line == 2);
    CHECK(set.clocks[1].name == "unicode");
    REQUIRE(sink.diagnostics().size() == 1);
    CHECK(sink.diagnostics()[0].code == "CON-SOURCE-ENCODING");
    CHECK(sink.diagnostics()[0].location.line == 5);
}
#endif

TEST_CASE("Clock periods with units, Quartus commands that need no action", "[constraints]") {
    FakeResolver r;
    auto p = parse("create_clock -name a -period \"40.000 ns\"\n"
                   "create_clock -name b -period {125 MHz}\n"
                   "create_clock -name c -period \"800 ps\"\n"
                   "derive_pll_clocks\n"
                   "derive_clock_uncertainty\n"
                   "set_time_format -unit ns -decimal_places 3\n"
                   "create_clock -period 40 -name {altera_reserved_tck} {altera_reserved_tck}\n",
                   r);
    REQUIRE(p.set.clocks.size() == 3);
    CHECK(p.set.clocks[0].periodNs == 40.0);
    CHECK(p.set.clocks[1].periodNs == 8.0);
    CHECK(p.set.clocks[2].periodNs == 0.8);
    CHECK(p.countCode("CON-UNKNOWN-COMMAND") == 0);
    CHECK(p.countCode("CON-UNMATCHED") == 1);
    REQUIRE(p.set.fitterJtagClocks.contains("altera_reserved_tck"));
    CHECK(p.set.fitterJtagClocks.at("altera_reserved_tck").line == 7);
    CHECK(std::ranges::all_of(p.diags, [](const Diagnostic& d) { return d.severity != Severity::Warning; }));
    // negative: an unknown unit
    auto q = parse("create_clock -name d -period \"8 furlongs\"\n", r);
    CHECK(q.countCode("CON-PARSE") == 1);
}

TEST_CASE("Only an explicit absent TCK target records a Quartus JTAG clock", "[constraints]") {
    FakeResolver resolver;
    const auto parsed = parse(R"(
        set tck [get_ports -nowarn altera_reserved_tck]
        create_clock -period 40 -name debug_clock $tck
        create_clock -period 40 -name typo [get_ports altera_reserved_tck_typo]
        create_clock -period 40 -name broad [get_ports altera_reserved_*]
        create_clock -period 40 -name mixed [get_ports {altera_reserved_tck absent}]
        create_clock -period 40 -name joined "$tck$tck"
        create_clock -period invalid -name invalid $tck
        create_clock -period 40 -name ordinary [get_ports clk]
    )", resolver);
    REQUIRE(parsed.set.fitterJtagClocks.size() == 1);
    CHECK(parsed.set.fitterJtagClocks.contains("debug_clock"));
    REQUIRE(parsed.set.clocks.size() == 1);
    CHECK(parsed.set.clocks.front().name == "ordinary");
    CHECK(std::ranges::count_if(parsed.diags, [](const Diagnostic& d) {
        return d.severity == Severity::Warning &&
               d.message.find("nothing matches 'altera_reserved_") != std::string::npos;
    }) == 2);
    CHECK(std::ranges::any_of(parsed.diags, [](const Diagnostic& d) {
        return d.severity == Severity::Info && d.message.find("dedicated Quartus JTAG port") != std::string::npos;
    }));
    CHECK(parsed.countCode("CON-PARSE") == 1);
}

TEST_CASE("Quartus collections: '|' names, registers by signal name, keepers, collection commands", "[constraints]") {
    auto b = test::buildDesign("module sync2(input clk, input d, output q);\n"
                               "  reg s1_reg, s2_reg;\n"
                               "  always @(posedge clk) begin s1_reg <= d; s2_reg <= s1_reg; end\n"
                               "  assign q = s2_reg;\n"
                               "endmodule\n"
                               "module pll(input inclk, output [1:0] clk);\n"
                               "  assign clk = {inclk, inclk};\n"
                               "endmodule\n"
                               "module top(input clk_a, input clk_b, input d, output q, output [1:0] pc);\n"
                               "  reg [1:0] a_reg;\n"
                               "  always @(posedge clk_a) a_reg <= {a_reg[0], d};\n"
                               "  sync2 u_s (.clk(clk_b), .d(a_reg[1]), .q(q));\n"
                               "  pll altpll_component (.inclk(clk_a), .clk(pc));\n"
                               "endmodule\n",
                               "top");
    graph::DesignView view(*b.design);
    DesignObjectResolver r(view);
    auto p = parse("set regs [get_registers \"u_s|s1_reg u_s|s2_reg\"]\n"
                   "set bits [get_registers {a_reg[*]}]\n"
                   "set all [get_registers *]\n"            // '*' crosses '|'
                   "set keep [get_keepers *_a]\n"           // a port
                   "set none [get_registers -nowarn nosuch*]\n"
                   "set n 0\n"
                   "foreach_in_collection reg $regs { if {[string_first]} {} ; incr n }\n"
                   "set name [get_node_info -name [get_registers u_s|s1_reg]]\n"
                   "set pin [get_pins altpll_component|clk[0]]\n"
                   "set rpin [get_pins u_s|s1_reg|clk]\n"
                   "set cells [get_cells u_s|*]\n"
                   "create_clock -name r[get_collection_size $regs]_b[get_collection_size $bits]_a[get_collection_size $all]_k[get_collection_size $keep]_n[get_collection_size $none]_f$n -period 1\n"
                   "create_clock -name x_$name -period 1\n"
                   "create_clock -name p[get_collection_size $pin]_rp[get_collection_size $rpin]_c[get_collection_size $cells] -period 1\n",
                   r);
    REQUIRE(p.set.clocks.size() == 3);
    CHECK(p.set.clocks[0].name == "r2_b1_a3_k1_n0_f2"); // a_reg as one vector cell with two bits
    CHECK(p.set.clocks[1].name == "x_u_s|s1_reg");
    CHECK(p.set.clocks[2].name == "p1_rp1_c2");
    CHECK(p.countCode("CON-UNMATCHED") == 0);
    // A normal HDL instance's name does not grant it generated IP aliases.
    auto q = parse("set x [get_pins u_s|nosuch]\n"
                   "set y [get_registers nosuch]\n"
                   "set z [get_pins altpll_component|auto_generated|pll1|clk[0]]\n",
                   r);
    CHECK(q.countCode("CON-UNMATCHED") == 3);
    // stars after the index (SNES_MiSTer: emu|sdram|st_num[*]*): the bits, any name suffix
    auto t = parse("set all [get_registers {a_reg[*]*}]\n"
                   "set one [get_registers {a_reg[1]*}]\n"
                   "set none [get_registers {a_reg[2]*}]\n" // negative: no such bit
                   "create_clock -name a[get_collection_size $all]_o[get_collection_size $one] -period 1\n",
                   r);
    REQUIRE(t.set.clocks.size() == 1);
    CHECK(t.set.clocks[0].name == "a1_o1");
    CHECK(t.countCode("CON-UNMATCHED") == 1);
    CHECK(r.quartus("a_reg[*]*", QuartusKind::Registers, false).at(0).bits.size() == 2);
    CHECK(r.quartus("a_reg[1]*", QuartusKind::Registers, false).at(0).bits.size() == 1);
}

TEST_CASE("Quartus indexed pin collections retain individual pins and their register bits", "[constraints]") {
    auto b = test::buildDesign(R"(
        module slice(input clk, input [0:2] data, output reg [0:2] stage);
            always @(posedge clk) stage <= data;
        endmodule
        module top(input clk, input [0:2] d, output [0:2] q);
            slice u(clk, d, q);
        endmodule
    )", "top");
    graph::DesignView view(*b.design);
    DesignObjectResolver resolver(view);
    for (const auto& [pattern, base, suffix] :
         {std::tuple{"u|data[*]", "u|data", ""}, std::tuple{"u|stage[*]|clk", "u|stage", "|clk"},
          std::tuple{"slice:u|stage[?]|d", "slice:u|stage", "|d"}}) {
        const auto pins = resolver.quartus(pattern, QuartusKind::Pins, false);
        REQUIRE(pins.size() == 3);
        for (int index = 0; index < 3; ++index) {
            const std::string name = std::string(base) + "[" + std::to_string(index) + "]" + suffix;
            const auto member = std::ranges::find(pins, name, &Object::name);
            REQUIRE(member != pins.end());
            const auto exact = resolver.quartus(name, QuartusKind::Pins, false);
            REQUIRE(exact.size() == 1);
            CHECK(exact[0].bits == member->bits);
            REQUIRE(member->bits.size() == 1);
            if (*suffix) {
                const auto cell = resolver.pinCells(*member);
                REQUIRE(cell.size() == 1);
                REQUIRE(cell[0].bits.size() == 1);
                CHECK(cell[0].bits[0].bit == static_cast<std::uint32_t>(2 - index));
            }
            else {
                CHECK(member->bits[0].bit == static_cast<std::uint32_t>(2 - index));
            }
        }
    }
    CHECK(resolver.quartus("u|stage[3]|d", QuartusKind::Pins, false).empty());
    CHECK(resolver.quartus("u|stage[3]|clk", QuartusKind::Pins, false).empty());
    const auto parsed = parse("set_false_path -from [get_ports d] -to [get_pins {u|stage[1]|d}]\n", resolver);
    REQUIRE(parsed.set.pathExceptions.size() == 1);
    REQUIRE(parsed.set.pathExceptions[0].to.size() == 1);
    CHECK(parsed.set.pathExceptions[0].to[0].bit.bit == 1);
    CHECK(parsed.set.pathExceptions[0].to[0].role == EndpointRole::Data);
}

TEST_CASE("Quartus hierarchical reset pin patterns target local register names", "[constraints]") {
    auto b = test::buildDesign(R"(
        module leaf(input clk, rst_n, d, output reg rst_sync);
            always @(posedge clk or negedge rst_n)
                if (!rst_n) rst_sync <= 0;
                else rst_sync <= d;
        endmodule
        module wrap(input clk, rst_n, d, output q);
            leaf nested(clk, rst_n, d, q);
        endmodule
        module top(input clk, rst_n, d, output q0, q1);
            leaf direct(clk, rst_n, d, q0);
            wrap parent(clk, rst_n, d, q1);
        endmodule
    )", "top");
    graph::DesignView view(*b.design);
    DesignObjectResolver resolver(view);
    CHECK(resolver.quartus("rst_sync|clrn", QuartusKind::Pins, false).empty());
    const auto result = parse("set_false_path -to [get_pins -hierarchical -nocase rst_sync|CLRN]\n", resolver);
    CHECK(result.countCode("CON-UNMATCHED") == 0);
    REQUIRE(result.set.pathExceptions.size() == 1);
    const auto& endpoints = result.set.pathExceptions[0].to;
    REQUIRE(endpoints.size() == 2);
    CHECK(endpoints[0].bit.inst != endpoints[1].bit.inst);
    CHECK(std::ranges::all_of(endpoints, [](const PathEndpoint& ep) { return ep.role == EndpointRole::AsyncClear; }));
}

TEST_CASE("Vivado names leave unnamed generate blocks out (genblk)", "[constraints]") {
    auto b = test::buildDesign("module leaf(input clk, input d, output reg q);\n"
                               "  always @(posedge clk) q <= d;\n"
                               "endmodule\n"
                               "module top(input clk, input [1:0] d, output [1:0] q);\n"
                               "  genvar n;\n"
                               "  generate if (1) begin\n"
                               "    for (n = 0; n < 2; n = n + 1) begin : g\n"
                               "      if (1) begin\n"
                               "        leaf u (.clk(clk), .d(d[n]), .q(q[n]));\n"
                               "      end\n"
                               "    end\n"
                               "  end endgenerate\n"
                               "endmodule\n",
                               "top");
    graph::DesignView view(*b.design);
    DesignObjectResolver r(view);
    CHECK(r.cells("g[0].u", false, false).size() == 1);                // as Vivado names it
    CHECK(r.cells("genblk1.g[0].genblk1.u", false, false).size() == 1); // as elaborated
    CHECK(r.cells("g[*].u/q_reg", false, false).size() == 2);
    CHECK(r.cellsRegexp("g\\[1\\]\\.u/q_reg", false, false).size() == 1);
    test::TempDir dir;
    dir.write("scope.xdc", "set_false_path -to [get_cells -regexp {^q_reg$}]\n");
    const auto p = parse("read_xdc -cells {g[1].u} scope.xdc\n", r, dir.path() / "t.sdc");
    CHECK(p.countCode("CON-UNMATCHED") == 0);
    REQUIRE(p.set.pathExceptions.size() == 1);
    const auto& targets = p.set.pathExceptions.front().to;
    REQUIRE(targets.size() == 1);
    CHECK(view.name(targets.front().bit) == "top.genblk1.g[1].genblk1.u.q");
    // negative: a wrong level still matches nothing
    CHECK(r.cells("g[0]", false, false).empty());
    CHECK(r.cells("u", false, false).empty());
}

TEST_CASE("Scoped constraints run in every instance of their module (read_xdc -ref)", "[constraints][scoped]") {
    auto b = test::buildDesign("module sync2(input clk_in, input clk_out, input d, output q);\n"
                               "  reg d_q, s1, s2;\n"
                               "  always @(posedge clk_in) d_q <= d;\n"
                               "  always @(posedge clk_out) begin s1 <= d_q; s2 <= s1; end\n"
                               "  assign q = s2;\n"
                               "endmodule\n"
                               "module top(input clk_a, input clk_b, input d, output q0, output q1);\n"
                               "  sync2 u0 (.clk_in(clk_a), .clk_out(clk_b), .d(d), .q(q0));\n"
                               "  sync2 u1 (.clk_in(clk_b), .clk_out(clk_a), .d(d), .q(q1));\n"
                               "endmodule\n",
                               "top");
    graph::DesignView view(*b.design);
    DesignObjectResolver r(view);
    test::TempDir dir;
    const auto fileName = dir.path() / "t.sdc";
    // as hdl-modules / open-logic write them: names relative to the instance,
    // get_ports for the instance's ports, abbreviated get_cell
    dir.write("sync2.tcl",
              "set clk_in [get_clocks -quiet -of_objects [get_ports clk_in]]\n"
              "set first [get_cell s1_reg]\n"
              "set_max_delay -datapath_only -from $clk_in -to $first 5\n"
              "set n [llength [get_cells -hier *s?_reg]]\n"
              "if {$n != 2} { create_clock -name wrong_scope -period 1 }\n");
    auto p = parse("create_clock -name a -period 10 [get_ports clk_a]\n"
                   "create_clock -name b -period 7 [get_ports clk_b]\n"
                   "read_xdc -quiet -ref sync2 sync2.tcl -unmanaged\n",
                   r, fileName);
    CHECK(p.countCode("CON-UNMATCHED") == 0);
    CHECK(p.countCode("CON-UNKNOWN-COMMAND") == 0);
    // one exception per instance, to that instance's first stage
    REQUIRE(p.set.pathExceptions.size() == 2);
    std::vector<std::string> to;
    std::vector<std::string> from;
    for (const auto& e : p.set.pathExceptions) {
        REQUIRE(e.to.size() == 1);
        to.push_back(view.name(e.to.front().bit));
        REQUIRE(e.fromClockQueries.size() == 1);
        const auto& candidates = e.fromClockQueries[0]->candidates;
        REQUIRE(candidates.size() == 1);
        REQUIRE(candidates[0].bits.size() == 1);
        REQUIRE(candidates[0].clockMembers);
        REQUIRE(candidates[0].clockMembers->size() == 1);
        CHECK(candidates[0].clockMembers->front().declarationId != 0);
        from.push_back(view.name(candidates[0].bits.front()));
    }
    std::ranges::sort(to);
    std::ranges::sort(from);
    CHECK(to == std::vector<std::string>{"top.u0.s1", "top.u1.s1"});
    CHECK(from == std::vector<std::string>{"top.u0.clk_in", "top.u1.clk_in"});
    // -hierarchical searches below the instance only (2 stages, not 4)
    CHECK(std::ranges::none_of(p.set.clocks, [](const ClockDef& c) { return c.name == "wrong_scope"; }));
    // each instance run has its own variables; the outer script keeps its own
    CHECK(p.set.files.size() == 1);

    // negative: a module the design does not have
    auto none = parse("read_xdc -ref nosuch sync2.tcl\n", r, fileName);
    CHECK(none.countCode("CON-UNMATCHED") == 1);
    CHECK(none.set.pathExceptions.empty());

    // scoped to the top: names as they are
    dir.write("top.tcl", "set_false_path -to [get_cells u0/s1_reg]\n");
    auto t = parse("read_xdc -ref top top.tcl\n", r, fileName);
    CHECK(t.set.pathExceptions.size() == 1);

    // without -ref: a plain constraint file
    auto plain = parse("read_xdc top.tcl\n", r, fileName);
    CHECK(plain.set.pathExceptions.size() == 1);
}

namespace {
struct TwoSyncs {
    test::BuiltDesign b = test::buildDesign("module sync2(input clk_in, input clk_out, input d, output q);\n"
                                            "  reg d_q, s1, s2;\n"
                                            "  always @(posedge clk_in) d_q <= d;\n"
                                            "  always @(posedge clk_out) begin s1 <= d_q; s2 <= s1; end\n"
                                            "  assign q = s2;\n"
                                            "endmodule\n"
                                            "module wrap(input ca, input cb, input d, output q);\n"
                                            "  sync2 inner (.clk_in(ca), .clk_out(cb), .d(d), .q(q));\n"
                                            "endmodule\n"
                                            "module top(input clk_a, input clk_b, input d, output q0, output q1);\n"
                                            "  sync2 u0 (.clk_in(clk_a), .clk_out(clk_b), .d(d), .q(q0));\n"
                                            "  wrap u1 (.ca(clk_b), .cb(clk_a), .d(d), .q(q1));\n"
                                            "endmodule\n",
                                            "top");
    graph::DesignView view{*b.design};
    DesignObjectResolver r{view};

    [[nodiscard]] std::vector<std::string> toNames(const Parsed& p) const {
        std::vector<std::string> out;
        for (const auto& e : p.set.pathExceptions)
            for (const auto& t : e.to)
                out.push_back(view.name(t.bit));
        std::ranges::sort(out);
        return out;
    }
};
} // namespace

TEST_CASE("current_instance: names relative to an instance, '..', reset, get_ports", "[constraints][scoped]") {
    TwoSyncs d;
    // as Digilent's synchronizer example writes it
    auto& r = d.r;
    auto a = parse("create_clock -name a -period 10 [get_ports clk_a]\n"
                   "current_instance -quiet\n"
                   "current_instance [get_cells u0]\n"
                   "set_false_path -to [get_cells s1_reg]\n"
                   "if {[current_instance .] != \"u0\"} { create_clock -name wrong_value -period 1 }\n"
                   // plain get_ports still names the top-level ports
                   "create_clock -name b -period 7 [get_ports clk_b]\n"
                   // the instance's own pins
                   "set ci [get_ports -scoped_to_current_instance clk_out]\n"
                   "if {[llength $ci] != 1} { create_clock -name wrong_pins -period 1 }\n"
                   "current_instance -quiet\n"
                   "current_instance u1/inner\n"
                   "set_false_path -to [get_cells s2_reg]\n"
                   "current_instance ..\n"
                   "set_false_path -to [get_cells inner/d_q_reg]\n"
                   "current_instance\n"
                   "set_false_path -to [get_cells u0/s2_reg]\n",
                   r);
    CHECK(a.countCode("CON-UNMATCHED") == 0);
    CHECK(a.countCode("CON-IGNORED") == 0); // current_instance is a command now, not an ignored one
    CHECK(d.toNames(a) == std::vector<std::string>{"top.u0.s1", "top.u0.s2", "top.u1.inner.d_q", "top.u1.inner.s2"});
    CHECK(std::ranges::count_if(a.set.clocks, [](const ClockDef& c) { return c.name.starts_with("wrong"); }) == 0);
    CHECK(std::ranges::count_if(a.set.clocks, [](const ClockDef& c) { return c.name == "b" && !c.sources.empty(); }) == 1);

    // negative: get_ports does not see the instance's pins without the option
    auto n = parse("current_instance u0\nset x [get_ports clk_out]\n", r);
    CHECK(n.countCode("CON-UNMATCHED") == 1);

    // negative: an instance that does not exist, or '..' above the top,
    // leaves the current instance unchanged
    auto bad = parse("current_instance nosuch\n"
                     "set_false_path -to [get_cells u0/s1_reg]\n"
                     "current_instance ..\n"
                     "current_instance [get_cells u0/s1_reg]\n"
                     "set_false_path -to [get_cells u0/s2_reg]\n",
                     r);
    CHECK(bad.countCode("CON-UNMATCHED") == 3);
    CHECK(d.toNames(bad) == std::vector<std::string>{"top.u0.s1", "top.u0.s2"});

    // the current instance ends with its file
    ConstraintSet set;
    CollectingDiagnosticSink sink;
    SdcReader reader(r, set, sink);
    reader.parse("current_instance u0\nset_false_path -to [get_cells s1_reg]\n", "a.xdc");
    reader.parse("set_false_path -to [get_cells u0/s2_reg]\n", "b.xdc");
    const auto diags = sink.take();
    CHECK(std::ranges::count_if(diags, [](const Diagnostic& x) { return x.code == "CON-UNMATCHED"; }) == 0);
    CHECK(set.pathExceptions.size() == 2);
}

TEST_CASE("current_instance inside scoped constraints stays within the instance", "[constraints][scoped]") {
    TwoSyncs d;
    test::TempDir dir;
    dir.write("wrap.tcl", "current_instance inner\n"
                          "set_false_path -to [get_cells s1_reg]\n"
                          "current_instance\n"
                          "set_false_path -to [get_cells inner/s2_reg]\n"
                          "current_instance ..\n" // above the scoped instance: refused
                          "set_false_path -to [get_cells inner/d_q_reg]\n");
    auto p = parse("read_xdc -ref wrap wrap.tcl\n", d.r, dir.path() / "t.sdc");
    CHECK(p.countCode("CON-UNMATCHED") == 1);
    CHECK(d.toNames(p) == std::vector<std::string>{"top.u1.inner.d_q", "top.u1.inner.s1", "top.u1.inner.s2"});
}

TEST_CASE("Scoped cell regexes match only relative names inside the instance", "[constraints][scoped]") {
    TwoSyncs d;
    const auto result = parse(R"(
        current_instance u0
        set_false_path -to [get_cells -regexp {^s1_reg$|u1/inner/s1_reg}]
        set_false_path -to [get_cells -regexp -nocase {D_Q_REG|S2_REG}]
        current_instance
        current_instance u1
        set_false_path -to [get_cells -regexp {^inner/s2_reg$}]
        set_false_path -to [get_cells -hierarchical -regexp {^s1_reg$|^u0/s2_reg$}]
        set matches [get_cells -regexp -quiet {^u0/.*$}]
        if {[llength $matches] != 0} { create_clock -name outside -period 1 }
    )", d.r);
    CHECK(result.countCode("CON-UNMATCHED") == 0);
    CHECK(result.set.clocks.empty());
    REQUIRE(result.set.pathExceptions.size() == 4);
    CHECK(d.toNames(result) == std::vector<std::string>{
        "top.u0.d_q", "top.u0.s1", "top.u0.s2", "top.u1.inner.s1", "top.u1.inner.s2"});
}

TEST_CASE("read_xdc imports into verified instance scopes", "[constraints][scoped]") {
    TwoSyncs d;
    test::TempDir dir;
    const auto fileName = dir.path() / "t.sdc";
    dir.write("child.xdc", "set_false_path -to [get_cells s1_reg]\n");
    dir.write("parent.xdc", "set_false_path -to [get_cells inner/s2_reg]\n");
    const auto valid = parse("read_xdc -cells {u0 u1/inner u0} child.xdc\n"
                             "read_xdc -ref wrap -cells inner child.xdc\n"
                             "read_xdc -ref wrap -cells [get_cells u1/inner] child.xdc\n"
                             "current_instance u1\n"
                             "read_xdc parent.xdc\n", d.r, fileName);
    CHECK(valid.countCode("CON-UNMATCHED") == 0);
    CHECK(d.toNames(valid) == std::vector<std::string>{
        "top.u0.s1", "top.u1.inner.s1", "top.u1.inner.s1", "top.u1.inner.s1", "top.u1.inner.s2"});
    const auto invalid = parse("read_xdc -quiet -cells {u0 missing} child.xdc\n"
                               "read_xdc -cells [get_cells -quiet missing] child.xdc\n"
                               "read_xdc -ref wrap -cells [get_cells u0] child.xdc\n"
                               "read_xdc -cells [get_cells {u0 u0/s1_reg}] child.xdc\n", d.r, fileName);
    CHECK(invalid.countCode("CON-UNMATCHED") == 4);
    CHECK(invalid.set.files.empty());
    CHECK(invalid.set.pathExceptions.empty());
}

TEST_CASE("get_ports -of_objects: the instance ports on nets (open-logic olo_intf_sync)", "[constraints][scoped]") {
    TwoSyncs d;
    test::TempDir dir;
    dir.write(
        "sync2.tcl",
        "set in_ffs [get_pins -of_objects [get_cells d_q_reg] -filter {REF_PIN_NAME == D}]\n"
        "set in_ports [get_ports -scoped_to_current_instance -prop_thru_buffers -of_objects [get_nets -of_objects "
        "$in_ffs]]\n"
        "if {[llength $in_ports] != 1} { create_clock -name wrong_ports -period 1 }\n"
        "set_max_delay -datapath_only 2 -from $in_ports\n");
    auto p = parse("read_xdc -ref sync2 sync2.tcl\n", d.r, dir.path() / "t.sdc");
    CHECK(p.countCode("CON-UNMATCHED") == 0);
    CHECK(p.countCode("CON-UNSUPPORTED-OPTION") == 0);
    CHECK(std::ranges::none_of(p.set.clocks, [](const ClockDef& c) { return c.name == "wrong_ports"; }));
    // Preserve each scoped pin even though both instances share the top-level input.
    REQUIRE(p.set.pathExceptions.size() == 2);
    std::vector<std::string> sources;
    for (const auto& e : p.set.pathExceptions) {
        CHECK(e.from.empty());
        REQUIRE(e.fromPins.size() == 1);
        sources.push_back(d.view.name(e.fromPins.front()));
    }
    std::ranges::sort(sources);
    CHECK(sources == std::vector<std::string>{"top.u0.d", "top.u1.inner.d"});
    // negative: no port on a net that stays inside the instance
    auto n = parse("set x [get_ports -of_objects [get_nets u0/s1]]\n", d.r);
    CHECK(n.countCode("CON-UNMATCHED") == 1);
}

TEST_CASE("Filters see one flip-flop per bit, as Vivado names them", "[constraints]") {
    auto b = test::buildDesign("module top(input clk, input [3:0] d, output [3:0] q, output [0:0] o, output s);\n"
                               "  reg [3:0] v; reg [0:0] one; reg sc;\n"
                               "  always @(posedge clk) begin v <= d; one <= d[0]; sc <= d[1]; end\n"
                               "  assign q = v; assign o = one; assign s = sc;\n"
                               "endmodule\n",
                               "top");
    graph::DesignView view(*b.design);
    DesignObjectResolver r(view);
    auto p = parse("set a [get_cells -hier -filter {NAME =~ *v_reg[2]}]\n"
                   "if {[llength $a] != 1} { create_clock -name wrong_a -period 1 }\n"
                   "set_false_path -to $a\n"
                   "set c [get_pins -hier -filter {NAME =~ *v_reg[*]/C}]\n"
                   "if {[llength $c] != 4} { create_clock -name wrong_c -period 1 }\n"
                   // a vector of one bit is named with its index
                   "set o [get_cells -hier -filter {NAME =~ *one_reg[0]}]\n"
                   "if {[llength $o] != 1} { create_clock -name wrong_o -period 1 }\n",
                   r);
    CHECK(std::ranges::none_of(p.set.clocks, [](const ClockDef& c) { return c.name.starts_with("wrong"); }));
    REQUIRE(p.set.pathExceptions.size() == 1);
    REQUIRE(p.set.pathExceptions.front().to.size() == 1);
    CHECK(view.name(p.set.pathExceptions.front().to.front().bit) == "top.v[2]");
    // negative: a scalar register is not indexed
    auto n = parse("set x [get_cells -hier -filter {NAME =~ *sc_reg[0]}]\n", r);
    CHECK(n.countCode("CON-UNMATCHED") == 1);
}

#if defined(__APPLE__)
TEST_CASE("Vivado net regexps select full hierarchical names and individual bits", "[constraints][xdc]") {
    auto built = test::buildDesign(R"(
module io(input I, IBUFDISABLE, T, T_extra, input [4:6] taps, input [7:7] one, output q);
    assign q = I ^ IBUFDISABLE ^ T ^ T_extra ^ taps[5] ^ one[7];
endmodule
module top(input a, b, c, d, input [4:6] taps, input [7:7] one, output q, mirror);
    io IOBUFDS_inst(a, b, c, d, taps, one, q);
    io sibling(a, b, c, d, taps, one, mirror);
endmodule
)", "top");
    graph::DesignView view(*built.design);
    DesignObjectResolver resolver(view);
    const auto parsed = parse(R"(
set selected [get_nets -quiet -hierarchical -regexp {.*IOBUFDS_inst/(I|IBUFDISABLE|T)$}]
create_clock -name selected -period 10 $selected
current_instance IOBUFDS_inst
create_clock -name bits -period 11 [get_nets -regexp -nocase {TAPS\[5\]|ONE\[7\]}]
set outside [get_nets -hierarchical -regexp {sibling/T}]
set short [get_nets -quiet -regexp {tap}]
set malformed [get_nets -quiet -regexp {(}]
create_clock -name filtered -period 12 [get_nets -regexp {.*} -filter {NAME == IOBUFDS_inst/T_extra}]
set invalid [get_nets -quiet -regexp {.*} -filter {TYPE == SIGNAL}]
)", resolver);
    REQUIRE(parsed.set.clocks.size() == 3);
    CHECK(parsed.set.clocks[0].sourceNames ==
          std::vector<std::string>{"IOBUFDS_inst/I", "IOBUFDS_inst/IBUFDISABLE", "IOBUFDS_inst/T"});
    CHECK(parsed.set.clocks[0].sources.size() == 3);
    CHECK(parsed.set.clocks[1].sourceNames == std::vector<std::string>{"IOBUFDS_inst/taps[5]", "IOBUFDS_inst/one[7]"});
    CHECK(parsed.set.clocks[1].sources.size() == 2);
    CHECK(parsed.set.clocks[2].sourceNames == std::vector<std::string>{"IOBUFDS_inst/T_extra"});
    CHECK(parsed.set.clocks[2].sources.size() == 1);
    CHECK(parsed.countCode("CON-UNMATCHED") == 1);
    CHECK(parsed.countCode("CON-PARSE") == 1);
    CHECK(parsed.countCode("CON-UNSUPPORTED-OPTION") == 1);
}
#endif

TEST_CASE("Quartus' set_clock_groups -exclusive is read as -asynchronous", "[constraints][quartus]") {
    FakeResolver r;
    auto p = parse("set_clock_groups -exclusive -group {a} -group [get_clocks {b}]\n"
                   "set_clock_groups -exclusive -physically_exclusive -group a -group b\n",
                   r);
    REQUIRE(p.set.groups.size() == 2);
    CHECK(p.set.groups[0].kind == GroupKind::Asynchronous);
    CHECK(p.set.groups[0].groups == std::vector<std::vector<std::string>>{{"a"}, {}});
    const auto& queries = p.set.groups[0].memberQueries;
    REQUIRE(queries.size() == 2);
    CHECK(queries[0].empty());
    REQUIRE(queries[1].size() == 1);
    checkNamedClockQuery(queries[1].front(), "b");
    CHECK(std::ranges::any_of(p.diags, [](const Diagnostic& d) { return d.code == "CON-EXCLUSIVE-AS-ASYNC"; }));
    // negative: an explicit kind stays as given
    CHECK(p.set.groups[1].kind == GroupKind::PhysicallyExclusive);
    // negative: no kind at all is still an error
    auto none = parse("set_clock_groups -group a -group b\n", r);
    CHECK(none.set.groups.empty());
    CHECK(std::ranges::any_of(none.diags, [](const Diagnostic& d) { return d.code == "CON-PARSE"; }));
}

TEST_CASE("Gowin SDC: '//' comments on their own line and after a command", "[constraints][gowin]") {
    // nestang nestang.sdc
    FakeResolver r;
    auto p = parse("// NES clocks\n"
                   "create_clock -name clk -period 37.04 [get_ports {clk}]       // 27 Mhz\n"
                   "//create_generated_clock -name x -source [get_ports {clk}] -divide_by 3 [get_ports {clk_b}]\n"
                   "report_timing -hold -from_clock [get_clocks {clk*}] -to_clock [get_clocks {clk*}] -max_paths 25\n",
                   r);
    CHECK(p.countCode("CON-PARSE") == 0);
    CHECK(p.countCode("CON-UNKNOWN-COMMAND") == 0);
    CHECK(p.countCode("CON-UNMATCHED") == 0);
    REQUIRE(p.set.clocks.size() == 1);
    CHECK(p.set.clocks[0].name == "clk");
    CHECK(p.set.clocks[0].periodNs == 37.04);
    // negative: '//' inside a word or in braces is not a comment
    auto q = parse("create_clock -name {a//b} -period 10 [get_ports clk]\n", r);
    REQUIRE(q.set.clocks.size() == 1);
    CHECK(q.set.clocks[0].name == "a//b");
}

TEST_CASE("Lattice preferences (.lpf): clocks and blocked clock paths as SDC", "[constraints][lpf]") {
    // f32c ulx3s_fer.lpf
    CollectingDiagnosticSink sink;
    const std::string lpf = "COMMERCIAL;\n"
                            "BLOCK RESETPATHS;\n"
                            "BLOCK ASYNCPATHS;\n"
                            "# a comment\n"
                            "FREQUENCY PORT \"clk\" 25 MHZ;\n"
                            "FREQUENCY NET \"u/pll_out\" 100.0 MHz HOLD_MARGIN 1 ns;\n"
                            "PERIOD PORT \"clk_b\" 8 NS;\n"
                            "LOCATE COMP \"clk\" SITE \"G2\";\n"
                            "IOBUF PORT \"clk\" IO_TYPE=LVCMOS33;\n"
                            "BLOCK PATH FROM CLKNET \"clk_90m\"\n"
                            "  TO CLKNET \"pixclk\";\n"
                            "MULTICYCLE FROM CLKNET \"a\" TO CLKNET \"b\" 2 X;\n"
                            "FREQUENCY 50 MHZ;\n";
    const std::string sdc = lpfToSdc(lpf, "t.lpf", sink);
    const auto diags = sink.take();
    for (const auto& d : diags)
        UNSCOPED_INFO(format(d));
    UNSCOPED_INFO(sdc);
    // one SDC line per preference line: diagnostics keep the preference's line
    std::vector<std::string> lines;
    std::istringstream in(sdc);
    for (std::string l; std::getline(in, l);)
        lines.push_back(l);
    REQUIRE(lines.size() >= 12);
    CHECK(lines[4] == "create_clock -name {clk} -period 40 [get_ports {clk}]");
    CHECK(lines[5] == "create_clock -name {u/pll_out} -period 10 [get_nets {u/pll_out}]");
    CHECK(lines[6] == "create_clock -name {clk_b} -period 8 [get_ports {clk_b}]");
    CHECK(lines[7].empty()); // LOCATE: physical
    CHECK(lines[9] == "set_false_path -from [get_clocks -of_objects [get_nets {clk_90m}]] -to "
                      "[get_clocks -of_objects [get_nets {pixclk}]]");
    CHECK(lines[11].empty());
    REQUIRE(std::ranges::count_if(diags, [](const Diagnostic& d) { return d.code == "CON-LPF-IGNORED"; }) == 1);
    const auto ign = std::ranges::find(diags, "CON-LPF-IGNORED", &Diagnostic::code);
    CHECK(std::ranges::find(ign->notes, "MULTICYCLE") != ign->notes.end());
    CHECK(std::ranges::find(ign->notes, "FREQUENCY (global)") != ign->notes.end());
    CHECK(std::ranges::none_of(diags, [](const Diagnostic& d) { return d.code == "CON-LPF-PARSE"; }));

    // the SDC reader takes the clocks
    FakeResolver r;
    auto p = parse(sdc, r);
    REQUIRE(p.set.clocks.size() >= 2);
    CHECK(p.set.clocks[0].name == "clk");
    CHECK(p.set.clocks[0].periodNs == 40.0);
    CHECK(isLpfFile("a/B.LPF"));
    CHECK_FALSE(isLpfFile("a.sdc"));

    test::TempDir dir;
    const auto file = dir.write("clocks.lpf", "PERIOD PORT \"clk_b\" 8 NS;\n");
    ConstraintSet mixed;
    SdcReader reader(r, mixed, sink);
    reader.parse("set_time_format -unit ps\n", "first.sdc");
    REQUIRE(reader.readFile(file));
    reader.parse("create_clock -name virtual_clock -period 5000\n", "second.sdc");
    REQUIRE(mixed.clocks.size() == 2);
    CHECK(mixed.clocks[0].periodNs == 8.0);
    CHECK(mixed.clocks[1].periodNs == 5.0);
}

TEST_CASE("Lattice preferences negative: malformed and unsupported timing preferences", "[constraints][lpf]") {
    CollectingDiagnosticSink sink;
    const std::string sdc = lpfToSdc("FREQUENCY PORT \"clk\" fast;\n"
                                     "BLOCK PATH FROM GROUP \"g\" TO CLKNET \"b\";\n"
                                     "BLOCK INTERCLOCKDOMAIN PATHS;\n",
                                     "t.lpf", sink);
    const auto diags = sink.take();
    CHECK(std::ranges::count_if(diags, [](const Diagnostic& d) { return d.code == "CON-LPF-PARSE"; }) == 3);
    CHECK(sdc.find("create_clock") == std::string::npos);
    CHECK(sdc.find("set_false_path") == std::string::npos);
}

TEST_CASE("LPF I/O preferences preserve the check and time reference", "[constraints][lpf]") {
    CollectingDiagnosticSink sink;
    const auto sdc = lpfToSdc(R"lpf(INPUT_SETUP PORT "data[0]" 4NS HOLD 1500ps CLKPORT="clk";
INPUT_SETUP data[1] INPUT_DELAY 2NS CLKNET = "u/ref";
CLOCK_TO_OUT PORT "q" MAX 5.7 ns MIN 1.2 ns CLKNET "u/ref";
CLOCK_TO_OUT port q2 OUTPUT_DELAY 800ps CLKPORT = clk;
CLOCK_TO_OUT PORT "q[*]" MAX 4.6 ns MIN -1200 ps CLKNET "u/ref" CLKOUT port "forwarded";
)lpf", "ports.lpf", sink);
    CHECK(sink.take().empty());
    CHECK(sdc.find("set_input_delay -clock [get_clocks -of_objects [get_ports {clk}]] -reference_pin [get_ports {clk}] -max "
                   "[expr {[get_property PERIOD [get_clocks -of_objects [get_ports {clk}]]] - (4)}] "
                   "[get_ports {data[0]}]; set_input_delay -clock [get_clocks -of_objects [get_ports {clk}]] "
                   "-reference_pin [get_ports {clk}] -min -1.5 [get_ports {data[0]}]") != std::string::npos);
    CHECK(sdc.find("set_input_delay -clock [get_clocks -of_objects [get_nets {u/ref}]] -reference_pin [get_nets {u/ref}] -max 2 "
                   "[get_ports {data[1]}]") != std::string::npos);
    CHECK(sdc.find("set_output_delay -clock [get_clocks -of_objects [get_nets {u/ref}]] -reference_pin [get_nets {u/ref}] -max "
                   "[expr {[get_property PERIOD [get_clocks -of_objects [get_nets {u/ref}]]] - (5.7)}] "
                   "[get_ports {q}]; set_output_delay -clock [get_clocks -of_objects [get_nets {u/ref}]] "
                   "-reference_pin [get_nets {u/ref}] -min -1.2 [get_ports {q}]") != std::string::npos);
    CHECK(sdc.find("set_output_delay -clock [get_clocks -of_objects [get_ports {clk}]] -reference_pin [get_ports {clk}] -max 0.8 "
                   "[get_ports {q2}]") != std::string::npos);
    CHECK(sdc.find("set_output_delay -lpf_launch_clock [get_nets {u/ref}] -reference_pin [get_ports {forwarded}] "
                   "-max -4.6 [get_ports {q[*]}]; set_output_delay -lpf_launch_clock [get_nets {u/ref}] "
                   "-reference_pin [get_ports {forwarded}] -min 1.2 [get_ports {q[*]}]") != std::string::npos);
}

TEST_CASE("LPF I/O preferences reject incomplete and unsupported clauses without applying a partial delay",
          "[constraints][lpf]") {
    CollectingDiagnosticSink sink;
    const auto sdc = lpfToSdc(R"lpf(INPUT_SETUP PORT "d" 4NS CLKPORT "a"
CLOCK_TO_OUT PORT "q" 5NS CLKPORT "a" CLKOUT NET "forwarded";
INPUT_SETUP PORT "d" 4NS HOLD 1 MHZ CLKPORT "a";
INPUT_SETUP ALLPORTS INPUT_DELAY 2NS CLKNET "clk";
CLOCK_TO_OUT PORT "q" MAX 5NS CLKNET "clk*";
PERIOD PORT "a" 10NS;
)lpf", "ports.lpf", sink);
    const auto diagnostics = sink.take();
    REQUIRE(diagnostics.size() == 5);
    for (std::size_t i = 0; i < diagnostics.size(); ++i) {
        CHECK(diagnostics[i].code == "CON-LPF-PARSE");
        CHECK(diagnostics[i].location.line == i + 1);
    }
    CHECK(sdc.find("set_input_delay") == std::string::npos);
    CHECK(sdc.find("set_output_delay") == std::string::npos);
    CHECK(sdc.find("create_clock -name {a} -period 10 [get_ports {a}]") != std::string::npos);
}

TEST_CASE("LPF imports complete timing preferences and recovers independent declarations", "[constraints][lpf]") {
    CollectingDiagnosticSink sink;
    const auto sdc = lpfToSdc(R"lpf(FREQUENCY PORT "a" 2MHZ
FREQUENCY PORT "a" 100MHz PAR_ADJ 40.0 HOLD_MARGIN 1ns;
FREQUENCY NET "unfinished
PERIOD PORT "b" 20ns; FREQUENCY NET "c" 50MHZ;
BLOCK PATH FROM CLKNET "a" FROM CLKNET "b" TO CLKNET "c";
BLOCK PATH FROM CLKNET "a" TO CLKNET "";
BLOCK PATH FROM CELL "src*" TO CELL "dst_reg/";
BLOCK PATH TO CELL
BLOCK;
BLOCK PATH FROM CLKNET "a" TO CLKNET "b"
)lpf", "recover.lpf", sink);
    REQUIRE(sdc.starts_with("\ncreate_clock -name {a} -period 10 "));
    CHECK(sdc.find("create_clock -name {b} -period 20 [get_ports {b}]; create_clock -name {c} -period 20") !=
          std::string::npos);
    CHECK(sdc.find("set_false_path -from [get_cells {src*}] -to [get_cells {dst_reg}]") != std::string::npos);
    CHECK(sdc.find("set_false_path -to [get_cells {BLOCK}]") != std::string::npos);
    CHECK(sdc.find("get_clocks") == std::string::npos);
    CHECK(sdc.find("unfinished") == std::string::npos);
    const auto diagnostics = sink.take();
    std::vector<std::uint32_t> failureLines;
    for (const auto& diagnostic : diagnostics) {
        CHECK(diagnostic.code == "CON-LPF-PARSE");
        failureLines.push_back(diagnostic.location.line);
    }
    CHECK(failureLines == std::vector<std::uint32_t>{1, 3, 5, 6, 10});
}

TEST_CASE("LPF blocks through a named net or pin and rejects invalid endpoints", "[constraints][lpf]") {
    CollectingDiagnosticSink sink;
    const auto sdc = lpfToSdc(R"lpf(BLOCK NET "data*"; BLOCK COMP "u/reg/" PIN "D";
BLOCK PATH FROM CLKNET "a" TO CELL "b";
BLOCK PATH FROM NET "data" TO CELL "b";
BLOCK NET "data" "other";
BLOCK NET "data other";
BLOCK COMP "u/reg" "PIN" "Q";
BLOCK COMP "u/*" PIN "Q";
BLOCK COMP "u/reg" PIN "";
BLOCK PATH FROM PORT "src" TO CELL "dst";
)lpf", "blocks.lpf", sink);
    CHECK(sdc == "set_false_path -through [get_nets {data*}]; set_false_path -through [get_pins {u/reg/D}]\n"
                 "\n\n\n\n\n\n\nset_false_path -from [get_ports {src}] -to [get_cells {dst}]\n\n");
    const auto diagnostics = sink.take();
    REQUIRE(diagnostics.size() == 7);
    for (std::size_t i = 0; i < diagnostics.size(); ++i) {
        CHECK(diagnostics[i].code == "CON-LPF-PARSE");
        CHECK(diagnostics[i].location.line == i + 2);
    }
}

TEST_CASE("LPF bus blocks resolve one complete file-local definition", "[constraints][lpf]") {
    CollectingDiagnosticSink sink;
    const auto sdc = lpfToSdc(R"lpf(BLOCK BUS local;
DEFINE BUS local NET "u/data[0]"
  NET "u/data[1]";
DEFINE BUS duplicate NET first;
BLOCK BUS duplicate;
DEFINE BUS duplicate NET second;
BLOCK BUS undefined;
DEFINE BUS incomplete NET first
BLOCK BUS incomplete;
DEFINE BUS pattern NET "data*";
BLOCK BUS pattern;
PERIOD PORT clk 10ns;
)lpf", "buses.lpf", sink);
    CHECK(sdc.starts_with("set_false_path -through [get_nets -lpf_bus {local} {u/data[0] u/data[1]}]\n"));
    CHECK(sdc.find("create_clock -name {clk} -period 10 [get_ports {clk}]") != std::string::npos);
    CHECK(sdc.find("set_false_path", 1) == std::string::npos);
    const auto diagnostics = sink.take();
    std::vector<std::uint32_t> lines;
    for (const auto& diagnostic : diagnostics) {
        CHECK(diagnostic.code == "CON-LPF-PARSE");
        lines.push_back(diagnostic.location.line);
    }
    std::ranges::sort(lines);
    CHECK(lines == std::vector<std::uint32_t>{5, 6, 7, 8, 9, 10, 11});
}

#if defined(__APPLE__)
TEST_CASE("LPF skips a bus block when any member is missing or ambiguous", "[constraints][lpf]") {
    test::TempDir dir;
    const auto file = dir.write("block.lpf", "DEFINE BUS bus NET first NET second;\nBLOCK BUS bus;\n");
    FakeResolver r;
    const graph::BitRef first{ir::InstanceId{0}, ir::NetId{0}, 0};
    const graph::BitRef second{ir::InstanceId{0}, ir::NetId{1}, 0};
    r.netObjects = {{ObjectKind::Net, "first", {first}}, {ObjectKind::Net, "second", {second}}};
    const auto verify = [&](std::string_view failure) {
        ConstraintSet set;
        CollectingDiagnosticSink sink;
        REQUIRE(SdcReader(r, set, sink).readFile(file));
        const auto diagnostics = sink.take();
        const auto member = std::ranges::find(diagnostics, kLpfBusMemberCode, &Diagnostic::code);
        if (failure.empty()) {
            REQUIRE(set.pathExceptions.size() == 1);
            REQUIRE(set.pathExceptions.front().through.size() == 1);
            CHECK(set.pathExceptions.front().through.front().bits == std::vector{first, second});
            CHECK(member == diagnostics.end());
        }
        else {
            CHECK(set.pathExceptions.empty());
            REQUIRE(member != diagnostics.end());
            CHECK(member->message.find(failure) != std::string::npos);
            CHECK(member->location.line == 2);
        }
    };
    verify("");
    r.netObjects.pop_back();
    verify("matches no net");
    r.netObjects.push_back({ObjectKind::Net, "second", {second}});
    r.netObjects.push_back({ObjectKind::Net, "second", {{ir::InstanceId{1}, ir::NetId{1}, 0}}});
    verify("is ambiguous");
}
#endif
