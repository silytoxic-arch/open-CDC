# opencdc import end to end, on copies of the Vivado and Quartus project examples (the
# example itself is never written): the project is written next to the .xpr,
# an existing project is not replaced without --force, the written project
# analyzes as the .xpr does, and a Vivado project is refused where an OpenCDC
# project is needed (waivers) or given as the output.
file(REMOVE_RECURSE "${WORK}")
file(COPY "${EXAMPLE_DIR}/" DESTINATION "${WORK}")
set(xpr "${WORK}/demo.xpr")

function(run expected_rc regex)
    execute_process(COMMAND "${EXE}" ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    set(all "${out}${err}")
    message("---- opencdc ${ARGN}: ${rc}\n${all}")
    if(NOT rc EQUAL ${expected_rc})
        message(FATAL_ERROR "exit code ${rc}, expected ${expected_rc}")
    endif()
    string(REGEX REPLACE "\r?\n" " " flat "${all}")
    if(NOT flat MATCHES "${regex}")
        message(FATAL_ERROR "output does not match: ${regex}")
    endif()
endfunction()

run(0 "PRJ-XPR-DISABLED.*Vivado project imported: 2 source\\(s\\), 2 constraint file\\(s\\), top 'demo_top'.*OpenCDC project written: .*demo.ocdc.json"
    import "${xpr}")
if(NOT EXISTS "${WORK}/demo.ocdc.json")
    message(FATAL_ERROR "demo.ocdc.json was not written next to the .xpr")
endif()
file(READ "${WORK}/demo.ocdc.json" pj)
string(REGEX REPLACE "[ \r\n]+" " " pj "${pj}")
if(NOT pj MATCHES "\"file\": \"rtl/demo_lib_sync.vhd\", \"library\": \"demo_lib\"" OR NOT pj MATCHES "\"rtl/include\""
   OR NOT pj MATCHES "\"ref\": \"demo_lib_sync\"" OR pj MATCHES "old_top" OR pj MATCHES "demo_tb")
    message(FATAL_ERROR "unexpected project:\n${pj}")
endif()
# negative: an existing project is kept
run(2 "exists \\(--force replaces it\\)" import "${xpr}")
run(0 "OpenCDC project written" import "${xpr}" --force)
if(CMAKE_HOST_APPLE)
    set(write_limited [=[trap '' XFSZ; ulimit -f 0 || exit 9; exec "$@"]=])
    set(dst "${WORK}/protected.ocdc.json")
    set(neighbor "${WORK}/project-neighbor.txt")
    file(WRITE "${neighbor}" "unrelated file\n")
    file(SHA256 "${neighbor}" neighbor_before)
    file(CREATE_LINK "project-neighbor.txt" "${dst}.tmp" SYMBOLIC RESULT tmp_link)
    run(0 "OpenCDC project written" import "${xpr}" -o "${dst}")
    file(SHA256 "${neighbor}" neighbor_after)
    if(IS_SYMLINK "${dst}" OR NOT neighbor_before STREQUAL neighbor_after OR
       (tmp_link STREQUAL "0" AND NOT IS_SYMLINK "${dst}.tmp"))
        message(FATAL_ERROR "Import changed an unrelated temporary-path neighbor")
    endif()

    file(SHA256 "${dst}" dst_before)
    execute_process(COMMAND /bin/sh -c "${write_limited}"
        sh "${EXE}" import "${xpr}" -o "${dst}" --force
        RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    file(SHA256 "${dst}" dst_after)
    if(NOT rc STREQUAL "1" OR NOT err MATCHES "PRJ-WRITE" OR
       out MATCHES "OpenCDC project written" OR NOT dst_before STREQUAL dst_after)
        message(FATAL_ERROR "Failed import did not preserve its manifest: ${rc}\n${out}${err}")
    endif()

    string(REPEAT " " 32768 padding)
    set(uncompressed "${WORK}/uncompressed.json")
    file(WRITE "${uncompressed}" "${pj}\n${padding}\n")
    file(SHA256 "${uncompressed}" plain_sha)
    foreach(kind IN ITEMS manifest report)
        set(compressed "${WORK}/compressed-${kind}.ocdc.json")
        execute_process(COMMAND /usr/bin/ditto --hfsCompression "${uncompressed}" "${compressed}"
            RESULT_VARIABLE compression_result ERROR_QUIET)
        if(NOT compression_result STREQUAL "0")
            message(STATUS "Skipping APFS compression checks because ditto could not create the fixture")
            break()
        endif()
        execute_process(COMMAND /usr/bin/stat -f %f "${compressed}" OUTPUT_VARIABLE flags
            OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
        math(EXPR has_compression "${flags} & 32")
        if(NOT has_compression)
            message(STATUS "Skipping APFS compression checks because ditto did not set UF_COMPRESSED")
            break()
        endif()
        file(SHA256 "${compressed}" compressed_sha)
        if(NOT compressed_sha STREQUAL plain_sha)
            message(FATAL_ERROR "ditto changed the logical contents of the compressed fixture")
        endif()
        execute_process(COMMAND /bin/chmod 0640 "${compressed}" COMMAND_ERROR_IS_FATAL ANY)
        execute_process(COMMAND /bin/chmod +a "everyone allow read" "${compressed}" COMMAND_ERROR_IS_FATAL ANY)
        execute_process(COMMAND /usr/bin/xattr -w org.opencdc.test keep "${compressed}" COMMAND_ERROR_IS_FATAL ANY)
        if(kind STREQUAL "manifest")
            set(command import "${xpr}" -o "${compressed}" --force)
            set(written "OpenCDC project written")
            set(write_error "1")
            set(diagnostic "PRJ-WRITE")
        else()
            set(command analyze "${WORK}/demo.ocdc.json" -q --json "${compressed}")
            set(written "CDC .*2 crossing path")
            set(write_error "2")
            set(diagnostic "cannot finish writing report")
        endif()
        execute_process(COMMAND /bin/sh -c "${write_limited}" sh "${EXE}" ${command}
            RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
        file(SHA256 "${compressed}" failed_sha)
        execute_process(COMMAND /usr/bin/stat -f %f "${compressed}" OUTPUT_VARIABLE failed_flags
            OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
        if(NOT rc STREQUAL write_error OR NOT err MATCHES "${diagnostic}" OR
           NOT failed_sha STREQUAL plain_sha OR NOT failed_flags STREQUAL flags)
            message(FATAL_ERROR "Failed ${kind} write changed a compressed original: ${rc}\n${out}${err}")
        endif()
        run(0 "${written}" ${command})
        file(READ "${compressed}" replacement)
        string(JSON json_type TYPE "${replacement}")
        execute_process(COMMAND /usr/bin/stat -f "%f %Lp" "${compressed}" OUTPUT_VARIABLE attributes
            OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
        execute_process(COMMAND /usr/bin/xattr -l "${compressed}" OUTPUT_VARIABLE xattrs COMMAND_ERROR_IS_FATAL ANY)
        execute_process(COMMAND /bin/ls -le "${compressed}" OUTPUT_VARIABLE acl COMMAND_ERROR_IS_FATAL ANY)
        if(NOT json_type STREQUAL "OBJECT" OR NOT attributes STREQUAL "0 640" OR
           NOT xattrs MATCHES "org[.]opencdc[.]test: keep" OR xattrs MATCHES "com[.]apple[.](decmpfs|ResourceFork)" OR
           NOT acl MATCHES "everyone allow read")
            message(FATAL_ERROR "Saving the compressed ${kind} changed its access, attributes or contents")
        endif()
        message(STATUS "Verified compressed ${kind} rollback and replacement")
    endforeach()

    set(dangling "${WORK}/dangling.ocdc.json")
    file(CREATE_LINK "missing-project-target" "${dangling}" SYMBOLIC RESULT link_result)
    if(link_result STREQUAL "0")
        run(2 "exists \\(--force replaces it\\)" import "${xpr}" -o "${dangling}")
        if(NOT IS_SYMLINK "${dangling}")
            message(FATAL_ERROR "Import without --force replaced a dangling link")
        endif()
        run(0 "OpenCDC project written" import "${xpr}" -o "${dangling}" --force)
        if(IS_SYMLINK "${dangling}" OR EXISTS "${WORK}/missing-project-target")
            message(FATAL_ERROR "Forced manifest import must replace the named entry")
        endif()
    endif()
    file(GLOB staged "${WORK}/.opencdc-report-*")
    if(staged)
        message(FATAL_ERROR "Import left staging files: ${staged}")
    endif()
endif()
# the written project analyzes as the .xpr
run(0 "CDC     : 2 crossing path\\(s\\), 1 synchronized, 1 unsynchronized" analyze "${WORK}/demo.ocdc.json" -q)
run(0 "Vivado project imported.*CDC     : 2 crossing path\\(s\\), 1 synchronized, 1 unsynchronized" analyze "${xpr}" -q)
# negatives: waivers need an OpenCDC project; the output must not be a .xpr; the input must be one
run(2 "is a vendor project .Vivado, Quartus, Gowin, Diamond.: waivers belong to an OpenCDC project" waive "${xpr}" --fingerprint 0 --rule CDC-003 --reason x)
run(2 "must be an OpenCDC project" import "${xpr}" -o "${WORK}/other.xpr")
run(2 "not a Vivado \\(.xpr\\), Quartus" import "${WORK}/demo.ocdc.json" -o "${WORK}/x.ocdc.json")

# a Quartus project: its first revision, written next to the .qpf
file(COPY "${QEXAMPLE_DIR}/" DESTINATION "${WORK}/q")
run(0 "Quartus project imported: 3 source\\(s\\), 1 constraint file\\(s\\), top 'demo_top' \\(revision 'demo', 1 IP file list\\(s\\)\\).*OpenCDC project written: .*demo.ocdc.json"
    import "${WORK}/q/demo.qpf")
file(READ "${WORK}/q/demo.ocdc.json" qj)
string(REGEX REPLACE "[ \r\n]+" " " qj "${qj}")
if(NOT qj MATCHES "\"ip/pll/demo_pll.v\"" OR NOT qj MATCHES "\"library\": \"demo_lib\"" OR NOT qj MATCHES "\"DEMO_WIDTH\": \"8\""
   OR NOT qj MATCHES "systemverilog-2017" OR NOT qj MATCHES [["constraintDialect": "quartus"]])
    message(FATAL_ERROR "unexpected project:\n${qj}")
endif()
run(3 "CDC     : 3 crossing path\\(s\\), 1 synchronized, 2 unsynchronized.*1 unsynchronized path\\(s\\) covered by a timing exception" analyze "${WORK}/q/demo.ocdc.json" -q)
# Waive every crossing that this imported project's timing exceptions cover.
run(0 "waiver 'W-1' added to .*waivers.json" waive "${WORK}/q/demo.ocdc.json" --timing-exception "*demo.sdc*"
    --rule "CDC-*" --reason "configuration, static while the counter runs")
run(3 "1 hit\\(s\\) waived.*'demo_top.mode_ext' \\(clk_ext\\) \\[waived by W-1\\]" analyze "${WORK}/q/demo.ocdc.json")
# negative: a selector of another constraint file waives nothing
run(0 "waiver 'W-2' added" waive "${WORK}/q/demo.ocdc.json" --timing-exception "*other.sdc*" --rule "CDC-*" --reason x)
run(3 "WAIVER-UNUSED[^\n]*W-2" analyze "${WORK}/q/demo.ocdc.json")
# negative: waivers need an OpenCDC project; a .qsf is not an output
run(2 "is a vendor project" waive "${WORK}/q/demo.qsf" --fingerprint 0 --rule CDC-003 --reason x)
run(2 "must be an OpenCDC project" import "${WORK}/q/demo.qpf" -o "${WORK}/q/other.qsf")

# This SDC starts with commands common to both dialects. No earlier command
# or hierarchy separator identifies the plain endpoint names as Quartus.
set(plain "${WORK}/plain")
file(MAKE_DIRECTORY "${plain}/exported")
file(WRITE "${plain}/top.v" [=[
module top(input clk_a, input clk_b, input d, output reg q);
    reg sent;
    always @(posedge clk_a) sent <= d;
    always @(posedge clk_b) q <= sent;
endmodule
]=])
file(WRITE "${plain}/top.sdc" [=[
create_clock -name a -period 10 [get_ports clk_a]
create_clock -name b -period 13 [get_ports clk_b]
set_clock_groups -asynchronous -group a -group b
set_input_delay -clock a 0 [get_ports d]
set_false_path -from {sent} -to {q}
]=])
file(WRITE "${plain}/board.qsf" [=[
set_global_assignment -name TOP_LEVEL_ENTITY top
set_global_assignment -name VERILOG_FILE top.v
set_global_assignment -name SDC_FILE top.sdc
]=])
set(saved "${plain}/exported/board.ocdc.json")
run(0 "OpenCDC project written" import "${plain}/board.qsf" -o "${saved}")
run(0 "1 unsynchronized path[(]s[)] covered by a timing exception"
    analyze "${plain}/board.qsf" -q --json "${plain}/direct.json")
run(0 "1 unsynchronized path[(]s[)] covered by a timing exception"
    analyze "${saved}" -q --json "${plain}/exported.json")
file(READ "${plain}/direct.json" direct)
file(READ "${plain}/exported.json" exported)
string(JSON direct_cdc GET "${direct}" cdc)
string(JSON exported_cdc GET "${exported}" cdc)
string(JSON exception GET "${exported_cdc}" paths 0 timingException)
if(NOT direct_cdc STREQUAL exported_cdc OR NOT exception MATCHES "set_false_path.*top[.]sdc:5")
    message(FATAL_ERROR "export changed the Quartus path exception")
endif()

file(READ "${saved}" saved_config)
string(JSON auto_config REMOVE "${saved_config}" constraintDialect)
set(legacy "${plain}/exported/legacy.ocdc.json")
file(WRITE "${legacy}" "${auto_config}\n")
run(0 "CON-IGNORED.*set_false_path" analyze "${legacy}" -q --json "${plain}/legacy.json")
file(READ "${plain}/legacy.json" legacy_json)
string(JSON legacy_exception GET "${legacy_json}" cdc paths 0 timingException)
if(NOT legacy_exception STREQUAL "")
    message(FATAL_ERROR "a legacy file without a dialect must retain automatic interpretation")
endif()
