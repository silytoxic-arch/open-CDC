file(MAKE_DIRECTORY "${WORK}")
file(WRITE "${WORK}/data.sdc" [=[
create_clock -name A -period 10 [get_ports clk_a]
create_clock -name B -period 13 [get_ports clk_b]
set_clock_groups -asynchronous -group A -group B
set_input_delay -clock A 0 [get_ports d]
]=])
file(WRITE "${WORK}/reset.sdc" "create_clock -name B -period 13 [get_ports clk_b]\n")
set(data_rtl [=[
module top(input clk_a,clk_b,d,output early,stable);
reg source;always @(posedge clk_a)source<=d;
reg m,s;always @(EDGE clk_b)begin m<=source;s<=m;end
assign early=EARLY;assign stable=s;
endmodule
]=])
set(reset_rtl [=[
module top(input clk_b,rst_n,output early,stable);
reg m,s;always @(posedge clk_b or negedge rst_n)if(!rst_n)begin m<=0;s<=0;end else begin m<=1;s<=m;end
assign early=EARLY;assign stable=s;
endmodule
]=])
set(packed_rtl [=[
module top(input clk_b,rst_n,output early,stable);
reg [1:0] m,s;
always @(posedge clk_b or negedge rst_n)if(!rst_n)begin m<=0;s<=0;end else begin m<=2'b11;s<=m;end
assign early=EARLY;assign stable=&s;
endmodule
]=])
set(vhdl_rtl [=[
library ieee;use ieee.std_logic_1164.all;
entity top is port(clk_a,clk_b,d:in std_logic;early,stable:out std_logic);end;
architecture rtl of top is signal source,m,s:std_logic;begin
process(clk_a)begin if rising_edge(clk_a)then source<=d;end if;end process;
process(clk_b)begin if rising_edge(clk_b)then m<=source;s<=m;end if;end process;
early<=EARLY;stable<=s;
end;
]=])
foreach(name IN ITEMS tap clean constant negative default_tap reset_tap reset_clean reset_constant
                      packed_lo packed_hi packed_clean packed_constant vhdl_tap vhdl_clean)
    set(early m)
    set(edge posedge)
    set(minimum 1)
    set(expected 5)
    set(constraint data)
    set(extension v)
    set(rtl "${data_rtl}")
    if(name MATCHES "^reset_")
        set(rtl "${reset_rtl}")
        set(constraint reset)
    elseif(name MATCHES "^packed_")
        set(rtl "${packed_rtl}")
        set(constraint reset)
        set(early "m[0]")
        if(name STREQUAL "packed_hi")
            set(early "m[1]")
        endif()
    elseif(name MATCHES "^vhdl_")
        set(rtl "${vhdl_rtl}")
        set(extension vhd)
    endif()
    if(name MATCHES "clean$")
        set(early s)
        if(name STREQUAL "packed_clean")
            set(early "s[0]")
        endif()
        set(expected 0)
    elseif(name MATCHES "constant$")
        set(early "${early} & 1'b0")
        set(expected 0)
    elseif(name STREQUAL "negative")
        set(edge negedge)
    elseif(name STREQUAL "default_tap")
        set(minimum 2)
    endif()
    string(REPLACE EARLY "${early}" rtl "${rtl}")
    string(REPLACE EDGE "${edge}" rtl "${rtl}")
    file(WRITE "${WORK}/${name}.${extension}" "${rtl}")
    file(WRITE "${WORK}/${name}.ocdc.json" "{\"format\":\"opencdc-project\",\"version\":1,\"top\":\"top\",\"sources\":[\"${name}.${extension}\"],\"constraints\":[\"${constraint}.sdc\"],\"options\":{\"minSyncStages\":${minimum}}}\n")
    foreach(mode IN ITEMS ordinary strict)
        set(flags)
        set(rc_expected 0)
        if(mode STREQUAL "strict")
            set(flags --require-clean)
            set(rc_expected ${expected})
        endif()
        execute_process(COMMAND "${EXE}" analyze "${WORK}/${name}.ocdc.json" --quiet ${flags}
            --json "${WORK}/${name}-${mode}.json" --html "${WORK}/${name}-${mode}.html"
            RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
        if(NOT rc STREQUAL "${rc_expected}")
            message(FATAL_ERROR "${name}/${mode} returned ${rc}, expected ${rc_expected}\n${stdout}${stderr}")
        endif()
        file(READ "${WORK}/${name}-${mode}.json" result)
        string(JSON count LENGTH "${result}" cdc paths)
        string(JSON path GET "${result}" cdc paths 0)
        string(JSON depth GET "${path}" synchronizerStages)
        string(JSON status GET "${path}" status)
        if(NOT count EQUAL 1 OR NOT depth EQUAL 2)
            message(FATAL_ERROR "${name} lost its actual two-stage chain")
        endif()
        if(NOT name STREQUAL "default_tap" AND NOT status STREQUAL "safe")
            message(FATAL_ERROR "lowering the configured minimum must preserve ordinary rule status")
        endif()
        if(mode STREQUAL "strict")
            string(JSON policy GET "${result}" acceptance policyVersion)
            string(JSON passed GET "${result}" acceptance passed)
            string(JSON blockers GET "${result}" acceptance blockers)
            if(NOT policy EQUAL 291 OR (expected EQUAL 0 AND NOT passed) OR (expected EQUAL 5 AND passed))
                message(FATAL_ERROR "${name} has the wrong strict verdict or policy")
            endif()
            if(expected EQUAL 5 AND minimum EQUAL 1)
                if(NOT blockers MATCHES "single-stage-synchronization" OR NOT path MATCHES "top-level output 'top.early'")
                    message(FATAL_ERROR "${name} omitted the first-stage output evidence")
                endif()
            elseif(blockers MATCHES "single-stage-synchronization")
                message(FATAL_ERROR "${name} incorrectly requires a single-stage output review")
            endif()
        endif()
    endforeach()
endforeach()
message(STATUS "Verified first-stage exposure with two-stage chains: scalar, negative edge, VHDL, reset and packed bits; second-stage and constant controls")

# Two independent chains for the desktop output-name filter. The low bits of
# taps are outside the eight endpoints drawn on the selected path.
file(WRITE "${WORK}/search.v" [=[
module top(input clk_a,clk_b,d,
output debug_probe,
output [15:0] taps,
output unrelated,stable,masked);
reg a,b,m,n,s,t;
always @(posedge clk_a)begin a<=d;b<=~d;end
always @(posedge clk_b)begin m<=a;s<=m;n<=b;t<=n;end
assign taps={{14{m}},~m,m^s};
assign debug_probe=~m;
assign unrelated=t;
assign stable=s;
assign masked=m & 1'b0;
endmodule
]=])
file(WRITE "${WORK}/search.ocdc.json" [=[{"format":"opencdc-project","version":1,"top":"top","sources":["search.v"],"constraints":["data.sdc"]}]=])
