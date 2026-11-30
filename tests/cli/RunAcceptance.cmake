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
if(NOT passed OR NOT policy EQUAL 2 OR NOT count EQUAL 0)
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

file(WRITE "${WORK}/clockless.v" "module top(output wire q); assign q = 1'b0; endmodule\n")
file(WRITE "${WORK}/clockless.ocdc.json" [=[
{"format":"opencdc-project","version":1,"name":"clockless","top":"top","sources":["clockless.v"]}
]=])
expect_blocked(clockless 5 no-clocks)

file(WRITE "${WORK}/broken.v" "module top(input ;\n")
file(WRITE "${WORK}/broken.ocdc.json" [=[
{"format":"opencdc-project","version":1,"name":"broken","top":"top","sources":["broken.v"]}
]=])
expect_blocked(broken 1 cdc-unavailable)
string(JSON blockers GET "${result}" acceptance blockers)
if(NOT blockers MATCHES "incomplete-stages")
    message(FATAL_ERROR "HDL parse failure should identify incomplete stages")
endif()

file(READ "${WORK}/clean.ocdc.json" clean_project)
string(REPLACE "clocks.sdc" "quiet_option.sdc" quiet_project "${clean_project}")
file(WRITE "${WORK}/quiet_option.ocdc.json" "${quiet_project}")
file(READ "${WORK}/clocks.sdc" clean_constraints)
file(WRITE "${WORK}/quiet_option.sdc" "${clean_constraints}set_false_path -quiet -unsupported_switch -from [get_ports d]\n")
run_case(quiet_option 0)
string(JSON diagnostics GET "${result}" diagnostics)
if(NOT diagnostics MATCHES "CON-UNKNOWN-OPTION")
    message(FATAL_ERROR "quiet option fixture did not reach the unknown option diagnostic")
endif()
expect_blocked(quiet_option 5 ignored-constraint-options)

set(qualified_rtl [=[
module top(input clk_a, clk_b, input [7:0] data_in, input valid_in, output reg [7:0] result);
    reg [7:0] source_data;
    reg source_valid, valid_meta, valid_sync;
    always @(posedge clk_a) begin
        source_data <= data_in;
        source_valid <= valid_in;
    end
    always @(posedge clk_b) begin
        valid_meta <= source_valid;
        valid_sync <= valid_meta;
        if (valid_sync)
            result <= source_data;
    end
endmodule
]=])
file(WRITE "${WORK}/qualified.v" "${qualified_rtl}")
file(WRITE "${WORK}/protocol.sdc" [=[
create_clock -name clk_a -period 10 [get_ports clk_a]
create_clock -name clk_b -period 13 [get_ports clk_b]
set_clock_groups -asynchronous -group clk_a -group clk_b
set_input_delay -clock clk_a 0 [get_ports {data_in[*] valid_in}]
]=])
set(protocol_project [=[
{"format":"opencdc-project","version":1,"name":"protocol","top":"top",
 "sources":["qualified.v"],"constraints":["protocol.sdc"]}
]=])
file(WRITE "${WORK}/qualified.ocdc.json" "${protocol_project}")
run_case(qualified 0)
string(JSON paths GET "${result}" cdc paths)
if(NOT paths MATCHES "protocol-unverified" OR NOT paths MATCHES "source data must be stable")
    message(FATAL_ERROR "qualified-data fixture did not exercise the unverified protocol")
endif()
expect_blocked(qualified 5 unverified-protocol-paths)
string(JSON blocker_count LENGTH "${result}" acceptance blockers)
string(JSON path_count GET "${result}" acceptance blockers 0 count)
if(NOT blocker_count EQUAL 1 OR NOT path_count EQUAL 1)
    message(FATAL_ERROR "only one qualified-data path should block acceptance")
endif()

string(REPLACE "if (valid_sync)\n            result <= source_data;" "result <= {8{valid_sync}};"
    verified_rtl "${qualified_rtl}")
string(REPLACE "qualified.v" "verified.v" verified_project "${protocol_project}")
file(WRITE "${WORK}/verified.v" "${verified_rtl}")
file(WRITE "${WORK}/verified.ocdc.json" "${verified_project}")
run_case(verified 0 --require-clean)
string(JSON passed GET "${result}" acceptance passed)
string(JSON paths GET "${result}" cdc paths)
if(NOT passed OR NOT paths MATCHES "necessary-conditions-verified")
    message(FATAL_ERROR "the two-flop path should pass strict acceptance")
endif()

set(toggle_fixture "${CMAKE_CURRENT_LIST_DIR}/../reference/toggle")
file(COPY "${toggle_fixture}/toggle.v" "${toggle_fixture}/toggle.sdc"
          "${toggle_fixture}/toggle.ocdc.json" DESTINATION "${WORK}")
run_case(toggle 0)
expect_blocked(toggle 5 unverified-protocol-paths)
string(JSON toggle_paths LENGTH "${result}" cdc paths)
string(JSON toggle_source GET "${result}" cdc paths 0 sourceRegister)
string(JSON toggle_destination GET "${result}" cdc paths 0 destinationRegister)
string(JSON toggle_status GET "${result}" cdc paths 0 status)
string(JSON toggle_sync_status GET "${result}" cdc paths 0 synchronizerStatus)
string(JSON toggle_assumptions GET "${result}" cdc paths 0 unverifiedConditions)
if(NOT toggle_paths EQUAL 1 OR NOT toggle_source STREQUAL "toggle_bridge.source_toggle" OR
   NOT toggle_destination STREQUAL "toggle_bridge.stage_1" OR NOT toggle_status STREQUAL "needs-review" OR
   NOT toggle_sync_status STREQUAL "protocol-unverified" OR NOT toggle_assumptions MATCHES "minimum event spacing")
    message(FATAL_ERROR "expected the toggle crossing at the first destination register with an event-spacing assumption")
endif()

set(output_tap_fixture "${CMAKE_CURRENT_LIST_DIR}/../reference/output-tap")
# Keep the reference constraints separate from this script's other projects.
set(output_tap_work "${WORK}/output-tap")
file(MAKE_DIRECTORY "${output_tap_work}")
file(COPY "${output_tap_fixture}/tap.v" "${output_tap_fixture}/clocks.sdc"
          "${output_tap_fixture}/early_tap.ocdc.json" "${output_tap_fixture}/clean_chain.ocdc.json"
     DESTINATION "${output_tap_work}")
run_case(output-tap/early_tap 0)
expect_blocked(output-tap/early_tap 5 violating-paths)
string(JSON tapped_path GET "${result}" cdc paths 0)
string(JSON tapped_source GET "${tapped_path}" sourceRegister)
string(JSON tapped_destination GET "${tapped_path}" destinationRegister)
string(JSON tapped_status GET "${tapped_path}" synchronizerStatus)
if(NOT tapped_source STREQUAL "early_tap.c.tx" OR NOT tapped_destination STREQUAL "early_tap.c.meta" OR
   NOT tapped_status STREQUAL "structure-recognized" OR NOT tapped_path MATCHES "CDC-002" OR
   NOT tapped_path MATCHES "top-level output 'early_tap.early'")
    message(FATAL_ERROR "expected CDC-002 with evidence of the first-stage output tap")
endif()

run_case(output-tap/clean_chain 0 --require-clean)
file(WRITE "${output_tap_work}/middle_tap.ocdc.json" [=[
{"format":"opencdc-project","version":1,"name":"middle_tap","top":"clean_chain",
 "sources":["tap.v"],"constraints":["clocks.sdc"],"options":{"minSyncStages":3}}
]=])
expect_blocked(output-tap/middle_tap 5 violating-paths)
string(JSON tapped_path GET "${result}" cdc paths 0)
string(JSON stage_count GET "${tapped_path}" synchronizerStages)
if(NOT stage_count EQUAL 3 OR NOT tapped_path MATCHES "CDC-002" OR
   NOT tapped_path MATCHES "top-level output 'clean_chain.stable'")
    message(FATAL_ERROR "expected a second-stage output tap in a three-stage synchronizer")
endif()

file(WRITE "${output_tap_work}/deep_chain.ocdc.json" [=[
{"format":"opencdc-project","version":1,"name":"deep_chain","top":"deep_chain",
 "sources":["tap.v"],"constraints":["clocks.sdc"],"options":{"minSyncStages":3}}
]=])
run_case(output-tap/deep_chain 0 --require-clean)

set(reset_release_work "${WORK}/reset-release")
file(MAKE_DIRECTORY "${reset_release_work}")
file(COPY "${CMAKE_CURRENT_LIST_DIR}/../reference/reset-release/reset.v" DESTINATION "${reset_release_work}")
file(WRITE "${reset_release_work}/clocks.sdc" "create_clock -name clk -period 10 [get_ports clk]\n")
foreach(top IN ITEMS correct_release wrong_reset_value wrong_reset_polarity shared_bus unverified_reset)
    file(WRITE "${reset_release_work}/${top}.ocdc.json"
        "{\"format\":\"opencdc-project\",\"version\":1,\"top\":\"${top}\","
        "\"sources\":[\"reset.v\"],\"constraints\":[\"clocks.sdc\"]}\n")
endforeach()

run_case(reset-release/correct_release 0 --require-clean)
string(JSON reset_path GET "${result}" cdc paths 0)
string(JSON reset_sync_status GET "${reset_path}" synchronizerStatus)
if(NOT reset_sync_status STREQUAL "necessary-conditions-verified")
    message(FATAL_ERROR "equivalent active-low and inverted active-high controls should verify")
endif()

expect_blocked(reset-release/wrong_reset_value 3 violating-paths)
string(JSON reset_hits GET "${result}" cdc paths 0 ruleHits)
if(NOT reset_hits MATCHES "CDC-006" OR NOT reset_hits MATCHES "asynchronous reset value differs")
    message(FATAL_ERROR "the vector reset value should fail the release sequence check")
endif()

expect_blocked(reset-release/wrong_reset_polarity 3 violating-paths)
string(JSON reset_hits GET "${result}" cdc paths 0 ruleHits)
if(NOT reset_hits MATCHES "CDC-006" OR NOT reset_hits MATCHES "same asynchronous reset assertion")
    message(FATAL_ERROR "opposite polarity on the same net should fail the reset assertion check")
endif()

expect_blocked(reset-release/shared_bus 3 violating-paths)
string(JSON failing_bit GET "${result}" cdc paths 0 synchronizerRegisters 1)
if(NOT failing_bit STREQUAL "shared_bus.stages[3]")
    message(FATAL_ERROR "the passing chain in the same vector must not hide the failing reset bit")
endif()

expect_blocked(reset-release/unverified_reset 5 unverified-protocol-paths)
string(JSON reset_status GET "${result}" cdc paths 0 status)
if(NOT reset_status STREQUAL "needs-review")
    message(FATAL_ERROR "distinct reset expressions with common sources should require review")
endif()

set(rejoin_work "${WORK}/output-reconvergence")
file(MAKE_DIRECTORY "${rejoin_work}")
file(COPY "${CMAKE_CURRENT_LIST_DIR}/../reference/output-reconvergence/rejoin.v" DESTINATION "${rejoin_work}")
file(COPY "${output_tap_fixture}/clocks.sdc" DESTINATION "${rejoin_work}")
foreach(top IN ITEMS output_rejoin registered_rejoin bidirectional_rejoin output_exclusive output_independent)
    file(WRITE "${rejoin_work}/${top}.ocdc.json"
        "{\"format\":\"opencdc-project\",\"version\":1,\"top\":\"${top}\","
        "\"sources\":[\"rejoin.v\"],\"constraints\":[\"clocks.sdc\"]}\n")
endforeach()

expect_blocked(output-reconvergence/output_rejoin 5 paths-at-risk)
string(JSON rejoin_paths GET "${result}" cdc paths)
string(JSON rejoin_count LENGTH "${rejoin_paths}")
if(NOT rejoin_count EQUAL 2)
    message(FATAL_ERROR "the top-level XOR should reunite the original two CDC paths")
endif()
foreach(index RANGE 0 1)
    string(JSON rejoin_hits GET "${rejoin_paths}" ${index} ruleHits)
    if(NOT rejoin_hits MATCHES "CDC-005" OR
       NOT rejoin_hits MATCHES "at 'output_rejoin.mismatch' \\(top-level output\\)")
        message(FATAL_ERROR "both crossings should report the top-level output meeting point")
    endif()
endforeach()

expect_blocked(output-reconvergence/registered_rejoin 5 paths-at-risk)
expect_blocked(output-reconvergence/bidirectional_rejoin 5 paths-at-risk)
string(JSON rejoin_hits GET "${result}" cdc paths 0 ruleHits)
if(NOT rejoin_hits MATCHES "CDC-005" OR NOT rejoin_hits MATCHES "bidirectional_rejoin.mismatch")
    message(FATAL_ERROR "the driven side of a bidirectional port should report the output meeting point")
endif()
run_case(output-reconvergence/output_exclusive 0 --require-clean)
run_case(output-reconvergence/output_independent 0 --require-clean)

file(READ "${rejoin_work}/clocks.sdc" rejoin_clocks)
file(WRITE "${rejoin_work}/pipelined.sdc" "${rejoin_clocks}set_input_delay -clock clk_b 0 [get_ports {mask sel}]\n")
foreach(case IN ITEMS pipelined_rejoin:0 pipelined_rejoin:1 pipelined_deep:1 pipelined_deep:2 pipelined_packed:2 pipelined_packed:3
                      pipelined_exclusive:2 pipelined_independent:2)
    string(REPLACE ":" ";" fields "${case}")
    list(GET fields 0 top)
    list(GET fields 1 depth)
    file(WRITE "${rejoin_work}/${top}-${depth}.ocdc.json"
        "{\"format\":\"opencdc-project\",\"version\":1,\"top\":\"${top}\","
        "\"sources\":[\"rejoin.v\"],\"constraints\":[\"pipelined.sdc\"],\"options\":{\"reconvergenceDepth\":${depth}}}\n")
endforeach()

foreach(case IN ITEMS pipelined_rejoin-0 pipelined_deep-1 pipelined_packed-2 pipelined_exclusive-2 pipelined_independent-2)
    run_case(output-reconvergence/${case} 0 --require-clean)
endforeach()
foreach(case IN ITEMS pipelined_rejoin-1 pipelined_deep-2 pipelined_packed-3)
    expect_blocked(output-reconvergence/${case} 5 paths-at-risk)
    string(REGEX REPLACE "-[0-9]+$" "" top "${case}")
    string(REGEX REPLACE "^.*-" "" depth "${case}")
    string(JSON rejoin_paths GET "${result}" cdc paths)
    string(JSON rejoin_count LENGTH "${rejoin_paths}")
    if(NOT rejoin_count EQUAL 2)
        message(FATAL_ERROR "${case} should retain the original two crossings")
    endif()
    foreach(index RANGE 0 1)
        string(JSON rejoin_hits GET "${rejoin_paths}" ${index} ruleHits)
        if(NOT rejoin_hits MATCHES "CDC-005" OR
           NOT rejoin_hits MATCHES "at '${top}.mismatch' \\(top-level output after ${depth} register level")
            message(FATAL_ERROR "both crossings should report the output at the expected register depth")
        endif()
    endforeach()
endforeach()

set(word_work "${WORK}/multibit-output")
file(MAKE_DIRECTORY "${word_work}")
file(COPY "${CMAKE_CURRENT_LIST_DIR}/../reference/multibit-output/vector_output.v"
          "${CMAKE_CURRENT_LIST_DIR}/../reference/multibit-output/clocks.sdc" DESTINATION "${word_work}")
file(READ "${word_work}/clocks.sdc" word_clocks)
file(WRITE "${word_work}/pipelined.sdc" "${word_clocks}set_input_delay -clock clk_b 0 [get_ports mask]\n")
foreach(top IN ITEMS vector_output vector_word vector_register vector_word_register vector_word_dynamic
                     vector_exclusive vector_separate)
    file(WRITE "${word_work}/${top}.ocdc.json"
        "{\"format\":\"opencdc-project\",\"version\":1,\"top\":\"${top}\","
        "\"sources\":[\"vector_output.v\"],\"constraints\":[\"clocks.sdc\"]}\n")
endforeach()
foreach(depth RANGE 0 1)
    file(WRITE "${word_work}/vector_pipelined-${depth}.ocdc.json"
        "{\"format\":\"opencdc-project\",\"version\":1,\"top\":\"vector_pipelined\","
        "\"sources\":[\"vector_output.v\"],\"constraints\":[\"pipelined.sdc\"],\"options\":{\"reconvergenceDepth\":${depth}}}\n")
endforeach()
file(WRITE "${word_work}/vector_guarded.ocdc.json"
    "{\"format\":\"opencdc-project\",\"version\":1,\"top\":\"vector_guarded\","
    "\"sources\":[\"vector_output.v\"],\"constraints\":[\"pipelined.sdc\"]}\n")

foreach(case IN ITEMS vector_output vector_word vector_register vector_word_register vector_pipelined-1
                      vector_exclusive vector_guarded vector_separate vector_word_dynamic vector_pipelined-0)
    if(case MATCHES "exclusive|guarded|separate|dynamic|-0$")
        set(expected_status "needs-review")
        expect_blocked(multibit-output/${case} 5 paths-need-review)
    else()
        set(expected_status "potential-risk")
        expect_blocked(multibit-output/${case} 5 paths-at-risk)
    endif()
    string(JSON word_paths GET "${result}" cdc paths)
    string(JSON word_count LENGTH "${word_paths}")
    set(expected_count 2)
    if(case MATCHES "^vector_word")
        set(expected_count 1)
    endif()
    if(NOT word_count EQUAL expected_count)
        message(FATAL_ERROR "${case} should retain its original CDC path count")
    endif()
    math(EXPR word_last "${word_count} - 1")
    foreach(index RANGE 0 ${word_last})
        string(JSON hits GET "${word_paths}" ${index} ruleHits)
        string(JSON status GET "${word_paths}" ${index} status)
        if(NOT hits MATCHES "CDC-008" OR hits MATCHES "CDC-005" OR NOT status STREQUAL expected_status)
            message(FATAL_ERROR "${case} should report CDC-008 as ${expected_status}, got ${status}: ${hits}")
        endif()
        if(status STREQUAL "potential-risk" AND NOT case MATCHES "register")
            string(JSON notes GET "${word_paths}" ${index} notes)
            if(NOT notes MATCHES "used together at top-level output .*invalid")
                message(FATAL_ERROR "${case} should identify the output that reads both synchronized bits")
            endif()
        endif()
    endforeach()
endforeach()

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

function(expect_invalid_waiver content diagnostic)
    file(WRITE "${WORK}/waiver.json" "${content}")
    expect_blocked(crossing 1 analysis-errors)
    string(JSON count GET "${result}" summary waivedHits)
    string(JSON diagnostics GET "${result}" diagnostics)
    if(NOT count EQUAL 0 OR NOT diagnostics MATCHES "${diagnostic}")
        message(FATAL_ERROR "Invalid waiver affected CDC findings or lacked ${diagnostic}\n${diagnostics}")
    endif()
endfunction()

string(REPLACE [=["source":"top.tx"]=] [=["source":["top.tx"]]=] bad_selector "${active}")
expect_invalid_waiver("${bad_selector}" WAIVER-INVALID)

string(REPLACE "2099-12-31" "2099-02-31" bad_date "${active}")
expect_invalid_waiver("${bad_date}" WAIVER-INVALID)

string(REPLACE [=["version":1]=] [=["version":"1"]=] bad_header "${active}")
expect_invalid_waiver("${bad_header}" WAIVER-SCHEMA)

string(REPLACE [=["version":1]=] [=["version":1e400]=] bad_numeric_header "${active}")
expect_invalid_waiver("${bad_numeric_header}" WAIVER-SCHEMA)

execute_process(COMMAND "${EXE}" waivers "${WORK}/crossing.ocdc.json" --fail-on invalid
    RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(NOT rc STREQUAL "4" OR NOT "${stdout}${stderr}" MATCHES "WAIVER-SCHEMA")
    message(FATAL_ERROR "expected waiver audit exit 4, got ${rc}\n${stdout}${stderr}")
endif()
