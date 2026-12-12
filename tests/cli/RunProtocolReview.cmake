file(MAKE_DIRECTORY "${WORK}")
file(WRITE "${WORK}/clean.v" [=[
module top(input a, b, d, output reg q);
    reg meta;
    always @(posedge b) begin meta <= d; q <= meta; end
endmodule
]=])
file(WRITE "${WORK}/clean.sdc" [=[
create_clock -name A -period 10 [get_ports a]
create_clock -name B -period 13 [get_ports b]
set_clock_groups -asynchronous -group [get_clocks A] -group [get_clocks B]
set_input_delay -clock A 0 [get_ports d]
]=])
file(WRITE "${WORK}/clean.ocdc.json" [=[
{"format":"opencdc-project","version":1,"top":"top","sources":["clean.v"],"constraints":["clean.sdc"]}
]=])
file(WRITE "${WORK}/protocol.v" [=[
module top(input a, b, output reg [7:0] q);
    reg [7:0] data = 0;
    reg valid = 0, meta = 0, sync = 0;
    always @(posedge a) begin data <= data + 1; valid <= ~valid; end
    always @(posedge b) begin meta <= valid; sync <= meta; if (sync) q <= data; end
endmodule
]=])
file(WRITE "${WORK}/protocol.ocdc.json" [=[
{"format":"opencdc-project","version":1,"top":"top","sources":["protocol.v"],"constraints":["clean.sdc"]}
]=])
# This design has no data input; omit the clean control's input-delay command.
file(READ "${WORK}/clean.sdc" clocks)
string(REPLACE "set_input_delay -clock A 0 [get_ports d]" "" clocks "${clocks}")
file(WRITE "${WORK}/protocol.sdc" "${clocks}")
file(READ "${WORK}/protocol.ocdc.json" protocol)
string(REPLACE "clean.sdc" "protocol.sdc" protocol "${protocol}")
file(WRITE "${WORK}/protocol.ocdc.json" "${protocol}")
foreach(fixture IN ITEMS pending protocol clean)
    if(fixture STREQUAL "pending")
        set(project "${SMOKE}")
        set(review 5)
    elseif(fixture STREQUAL "protocol")
        set(project "${WORK}/protocol.ocdc.json")
        set(review 2)
    else()
        set(project "${WORK}/clean.ocdc.json")
        set(review 0)
    endif()
    foreach(mode IN ITEMS full quiet)
        foreach(strict IN ITEMS normal strict)
            set(options)
            set(expected 0)
            if(mode STREQUAL "quiet")
                list(APPEND options --quiet)
            endif()
            if(strict STREQUAL "strict")
                list(APPEND options --require-clean)
                if(NOT fixture STREQUAL "clean")
                    set(expected 5)
                endif()
            endif()
            set(report "${WORK}/${fixture}-${mode}-${strict}.json")
            execute_process(COMMAND "${EXE}" analyze "${project}" ${options} --json "${report}"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 20)
            if(NOT "${rc}" STREQUAL "${expected}" OR
               NOT out MATCHES "${review} path\\(s\\) need review")
                message(FATAL_ERROR "${fixture}/${mode}/${strict}: code ${rc}, expected ${expected}, review ${review}\n${out}${err}")
            endif()
            file(READ "${report}" json)
            if(fixture STREQUAL "pending")
                if(NOT out MATCHES "clk_a -> clk_b \\(asynchronous\\): 6 path\\(s\\), 6 synchronized, 5 need review")
                    message(FATAL_ERROR "Clock pair review summary omitted the protocol-only path: ${out}")
                endif()
                if(mode STREQUAL "full" AND
                   (NOT out MATCHES "#0 \\[needs-review\\] top.u_tx.data" OR
                    NOT out MATCHES "No unwaived rule violations" OR
                    NOT out MATCHES "#2 \\[safe\\] top.u_tx.valid"))
                    message(FATAL_ERROR "Path presentation lost pending/clean or rule evidence: ${out}")
                endif()
                string(JSON raw GET "${json}" cdc paths 0 status)
                string(JSON protocol GET "${json}" cdc paths 0 synchronizerStatus)
                string(JSON count GET "${json}" summary pathsNeedReview)
                if(NOT raw STREQUAL "safe" OR NOT protocol STREQUAL "protocol-unverified" OR NOT count EQUAL 4)
                    message(FATAL_ERROR "Readable review presentation changed raw JSON rule status")
                endif()
                if(strict STREQUAL "strict" AND
                   (NOT out MATCHES "unverified-protocol-paths: 1" OR NOT out MATCHES "paths-need-review: 4"))
                    message(FATAL_ERROR "Strict acceptance evidence changed: ${out}")
                endif()
            elseif(fixture STREQUAL "protocol")
                string(JSON raw GET "${json}" cdc paths 1 status)
                string(JSON count GET "${json}" summary pathsNeedReview)
                string(JSON errors GET "${json}" summary violationsError)
                string(JSON warnings GET "${json}" summary violationsWarning)
                if(NOT raw STREQUAL "safe" OR NOT count EQUAL 1 OR NOT errors EQUAL 0 OR NOT warnings EQUAL 0)
                    message(FATAL_ERROR "Protocol-only control lost clear rule status: ${json}")
                endif()
                if(mode STREQUAL "full" AND (NOT out MATCHES "#1 \\[needs-review\\] top.data" OR
                   NOT out MATCHES "No unwaived rule violations"))
                    message(FATAL_ERROR "Protocol-only data still appears safe: ${out}")
                endif()
                if(strict STREQUAL "strict" AND NOT out MATCHES "unverified-protocol-paths: 2")
                    message(FATAL_ERROR "Strict mode accepted an unverified protocol: ${out}")
                endif()
            elseif(mode STREQUAL "full" AND (NOT out MATCHES "#0 \\[safe\\]" OR out MATCHES "Rule checks:"))
                message(FATAL_ERROR "The verified two-stage control no longer presents as safe: ${out}")
            endif()
        endforeach()
    endforeach()
endforeach()
message(STATUS "Verified pending protocol presentation, verified two-stage control, raw JSON and normal/strict exit codes")
