file(MAKE_DIRECTORY "${WORK}")
file(WRITE "${WORK}/top.v" [=[
module top(input a, b, c, d, output reg qa, qb, qc);
    always @(posedge a) qa <= d;
    always @(posedge b) qb <= d;
    always @(posedge c) qc <= d;
endmodule
]=])
file(WRITE "${WORK}/top.sdc" [=[
create_clock -name A -period 10 [get_ports a]
create_clock -name B -period 11 [get_ports b]
create_clock -name C -period 12 [get_ports c]
set_false_path -from [get_clocks A] -to [get_clocks B]
set_input_delay -clock A 0 [get_ports missing]
]=])
file(WRITE "${WORK}/project.ocdc.json" [=[
{"format":"opencdc-project","version":1,"top":"top","sources":["top.v"],"constraints":["top.sdc"]}
]=])

foreach(mode IN ITEMS full quiet)
    set(options)
    if(mode STREQUAL "quiet")
        list(APPEND options --quiet)
    endif()
    execute_process(COMMAND "${EXE}" analyze "${WORK}/project.ocdc.json" --require-clean
        --json "${WORK}/${mode}.json" ${options}
        RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT rc STREQUAL "5" OR NOT stdout MATCHES "Strict CDC check: failed" OR
       NOT stdout MATCHES "analysis-warnings: 1" OR NOT stdout MATCHES [[Summary : 0 error\(s\), 1 warning\(s\)]] OR
       NOT stdout MATCHES [[warning\[CON-UNMATCHED\].*nothing matches 'missing']] OR
       NOT stdout MATCHES [=[info\[CDC-NO-DOMAIN\]]=])
        message(FATAL_ERROR "${mode} output lost diagnostics or strict acceptance: ${rc}\n${stdout}${stderr}")
    endif()
    if(mode STREQUAL "quiet")
        string(REGEX MATCHALL [=[info\[CLK-RELATION-UNKNOWN\]]=] diagnostic_lines "${stdout}")
        list(LENGTH diagnostic_lines diagnostic_count)
        if(NOT stdout MATCHES [[Clock relations: 3 clock pair\(s\)]] OR
           NOT stdout MATCHES [[CLK-RELATION-UNKNOWN\]: 3 clock pair\(s\) with unknown relations]] OR
           NOT diagnostic_count EQUAL 1 OR stdout MATCHES "A -> B :|B -> A :|A <-> C :|relation of clocks")
            message(FATAL_ERROR "Quiet output did not summarize clock pairs:\n${stdout}")
        endif()
    elseif(NOT stdout MATCHES "A -> B : asynchronous" OR NOT stdout MATCHES "B -> A : unknown" OR
           NOT stdout MATCHES "A <-> C : unknown" OR NOT stdout MATCHES "relation of clocks 'B' to 'A' is unknown")
        message(FATAL_ERROR "Default output lost directional clock evidence:\n${stdout}")
    endif()
endforeach()

file(READ "${WORK}/full.json" full)
file(READ "${WORK}/quiet.json" quiet)
foreach(section IN ITEMS clockAnalysis diagnostics acceptance summary cdc)
    string(JSON full_section GET "${full}" "${section}")
    string(JSON quiet_section GET "${quiet}" "${section}")
    if(NOT full_section STREQUAL quiet_section)
        message(FATAL_ERROR "Quiet export changed the ${section} section")
    endif()
endforeach()
string(JSON relations LENGTH "${quiet}" clockAnalysis relations)
string(JSON reverse GET "${quiet}" clockAnalysis relations 0 reverseRelation)
if(NOT relations EQUAL 3 OR NOT reverse STREQUAL "unknown")
    message(FATAL_ERROR "Quiet export omitted clock pairs or reverse evidence")
endif()

file(WRITE "${WORK}/bad.v" "module top(output q); assign q = ; endmodule\n")
file(WRITE "${WORK}/bad.ocdc.json" [=[
{"format":"opencdc-project","version":1,"top":"top","sources":["bad.v"]}
]=])
execute_process(COMMAND "${EXE}" analyze "${WORK}/bad.ocdc.json" -q
    RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(NOT rc STREQUAL "1" OR NOT stdout MATCHES [[error\[]] OR stdout MATCHES "Clock relations:")
    message(FATAL_ERROR "Quiet output lost a frontend error or printed a relation summary without clocks:\n${stdout}${stderr}")
endif()
