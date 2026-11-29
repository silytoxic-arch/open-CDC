file(MAKE_DIRECTORY "${WORK}")
file(WRITE "${WORK}/top.v" [=[
module top(input clk, input d, output reg q);
    always @(posedge clk) q <= d;
endmodule
]=])
file(WRITE "${WORK}/clocks.sdc" [=[
create_clock -name clk -period 10 [get_ports clk]
set_input_delay -clock clk 0 [get_ports d]
]=])
file(WRITE "${WORK}/clean.ocdc.json" [=[
{"format":"opencdc-project","version":1,"name":"clean","top":"top",
 "sources":["top.v"],"constraints":["clocks.sdc"]}
]=])
file(WRITE "${WORK}/unconstrained.ocdc.json" [=[
{"format":"opencdc-project","version":1,"name":"unconstrained","top":"top","sources":["top.v"]}
]=])
file(WRITE "${WORK}/assumed.ocdc.json" [=[
{"format":"opencdc-project","version":1,"name":"assumed","top":"top",
 "sources":["top.v"],"constraints":["clocks.sdc"],"options":{"unknownClockRelation":"assume_sync"}}
]=])
file(WRITE "${WORK}/blackbox.v" [=[
module top(input clk, output reg q);
    wire data;
    missing_ip ip(.d(data));
    always @(posedge clk) q <= data;
endmodule
]=])
file(WRITE "${WORK}/blackbox.ocdc.json" [=[
{"format":"opencdc-project","version":1,"name":"blackbox","top":"top","sources":["blackbox.v"]}
]=])

function(run_case name expected_rc)
    set(report "${WORK}/${name}-result.json")
    file(REMOVE "${report}")
    execute_process(COMMAND "${EXE}" analyze "${WORK}/${name}.ocdc.json" --quiet --json "${report}" ${ARGN}
        RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT rc STREQUAL "${expected_rc}")
        message(FATAL_ERROR "${name} returned ${rc}, expected ${expected_rc}\n${stdout}${stderr}")
    endif()
    file(READ "${report}" json)
    set(result "${json}" PARENT_SCOPE)
endfunction()

run_case(clean 0 --require-clean)
string(JSON passed GET "${result}" acceptance passed)
string(JSON policy GET "${result}" acceptance policyVersion)
string(JSON count LENGTH "${result}" acceptance blockers)
if(NOT passed OR NOT policy EQUAL 1 OR NOT count EQUAL 0)
    message(FATAL_ERROR "Clean design did not pass the strict check")
endif()

run_case(unconstrained 0)
string(JSON value ERROR_VARIABLE missing GET "${result}" acceptance)
if(missing STREQUAL "NOTFOUND")
    message(FATAL_ERROR "Default analysis should omit the opt-in acceptance report")
endif()

function(expect_blocked name expected_rc code)
    run_case("${name}" "${expected_rc}" --require-clean ${ARGN})
    string(JSON passed GET "${result}" acceptance passed)
    string(JSON blockers GET "${result}" acceptance blockers)
    if(passed OR NOT blockers MATCHES "\"code\"[ \t]*:[ \t]*\"${code}\"")
        message(FATAL_ERROR "${name} did not report ${code}\n${blockers}")
    endif()
    set(result "${result}" PARENT_SCOPE)
endfunction()

expect_blocked(unconstrained 5 excluded-sources)
expect_blocked(assumed 5 clock-policy-assumes-relation)
expect_blocked(blackbox 1 analysis-errors)
expect_blocked(blackbox 5 analysis-warnings --blackbox-unknown)

file(WRITE "${WORK}/crossing.v" [=[
module top(input a, b, input [7:0] d, output reg [7:0] q);
    reg [7:0] tx;
    always @(posedge a) tx <= d;
    always @(posedge b) q <= tx;
endmodule
]=])
file(WRITE "${WORK}/crossing.sdc" [=[
create_clock -name a -period 10 [get_ports a]
create_clock -name b -period 13 [get_ports b]
set_clock_groups -asynchronous -group a -group b
set_input_delay -clock a 0 [get_ports d]
]=])
file(WRITE "${WORK}/crossing.ocdc.json" [=[
{"format":"opencdc-project","version":1,"name":"crossing","top":"top",
 "sources":["crossing.v"],"constraints":["crossing.sdc"],"waivers":["waiver.json"]}
]=])
set(waivers [=[
{"format":"opencdc-waivers","version":1,"waivers":[
 {"id":"W-TEST","source":"top.tx","destination":"top.q",
  "reason":"Exercise a reviewed crossing","expires":"@expiry@"}
]}
]=])
string(REPLACE "@expiry@" "2099-12-31" active "${waivers}")
file(WRITE "${WORK}/waiver.json" "${active}")
run_case(crossing 0 --require-clean)
string(JSON passed GET "${result}" acceptance passed)
string(JSON waived GET "${result}" summary waivedHits)
if(NOT passed OR waived LESS 1)
    message(FATAL_ERROR "Active waiver did not cover the review result")
endif()
string(REPLACE "@expiry@" "2000-01-01" expired "${waivers}")
file(WRITE "${WORK}/waiver.json" "${expired}")
expect_blocked(crossing 3 violating-paths)
string(JSON count GET "${result}" summary waivedHits)
if(NOT count EQUAL 0)
    message(FATAL_ERROR "Expired waiver must not cover any findings")
endif()
