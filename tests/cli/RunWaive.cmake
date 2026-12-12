# opencdc waive end to end, on a copy of an example project (the example
# itself is never written): waive the path with fingerprint FP for RULE,
# check the waiver file is created and added to the project, the analysis
# shows the hit waived, and a duplicate id is refused.
file(REMOVE_RECURSE "${WORK}")
file(COPY "${EXAMPLE_DIR}/" DESTINATION "${WORK}")
file(REMOVE "${WORK}/waivers.json") # start without a waiver file
set(project "${WORK}/cdc_advanced.ocdc.json")

execute_process(COMMAND "${EXE}" analyze "${project}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
string(REGEX MATCH "a_kick[^\n]*fingerprint=([0-9a-f]+)" m "${out}")
if(NOT CMAKE_MATCH_1)
    message(FATAL_ERROR "no fingerprint printed for the a_kick path:\n${out}")
endif()
set(fp "${CMAKE_MATCH_1}")
string(REGEX MATCH "Rules   : [^\n]*" before "${out}")

# negative: no reason
execute_process(COMMAND "${EXE}" waive "${project}" --fingerprint ${fp} --rule CDC-007
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 2)
    message(FATAL_ERROR "waive without --reason: exit code ${rc}, expected 2")
endif()

execute_process(COMMAND "${EXE}" waive "${project}" --fingerprint ${fp} --rule CDC-007 --reason "level, held for many cycles"
    --author ci RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
message("${out}${err}")
if(NOT rc EQUAL 0 OR NOT out MATCHES "waiver 'W-1' added to .*waivers.json.*waiver file added to project")
    message(FATAL_ERROR "waive failed: ${rc}")
endif()
if(NOT EXISTS "${WORK}/waivers.json")
    message(FATAL_ERROR "waivers.json was not created")
endif()
file(READ "${project}" pj)
if(NOT pj MATCHES "\"waivers\": *\\[[^]]*waivers.json")
    message(FATAL_ERROR "the project does not list waivers.json:\n${pj}")
endif()

execute_process(COMMAND "${EXE}" analyze "${project}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT out MATCHES "CDC-007[^\n]*\\[waived by W-1\\]" OR NOT out MATCHES "1 hit\\(s\\) waived" OR out MATCHES "WAIVER-UNUSED")
    message(FATAL_ERROR "the hit is not waived after 'opencdc waive' (before: ${before}):\n${out}")
endif()

# negative: the same id again
execute_process(COMMAND "${EXE}" waive "${project}" --fingerprint ${fp} --rule CDC-007 --reason again --id W-1
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 2 OR NOT err MATCHES "already exists")
    message(FATAL_ERROR "a duplicate waiver id was not refused: ${rc} ${err}")
endif()
# remove it again: the hit is open, the file stays in the project
execute_process(COMMAND "${EXE}" waive "${project}" --remove W-1 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 0 OR NOT out MATCHES "waiver 'W-1' removed from .*waivers.json")
    message(FATAL_ERROR "waive --remove failed: ${rc} ${out}${err}")
endif()
execute_process(COMMAND "${EXE}" analyze "${project}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(out MATCHES "waived by W-1" OR NOT out MATCHES "CDC-007")
    message(FATAL_ERROR "the hit is still waived after --remove:\n${out}")
endif()
# negative: an id no waiver file has
execute_process(COMMAND "${EXE}" waive "${project}" --remove W-9 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 2 OR NOT err MATCHES "no waiver 'W-9'")
    message(FATAL_ERROR "removing an unknown waiver did not fail: ${rc} ${err}")
endif()
message("opencdc waive: ok (fingerprint ${fp})")

# A duplicated approval cannot cover a crossing; a distinct approval still can.
file(WRITE "${WORK}/waiver_conflict.v" [=[
module top(input clk_a, clk_b, input [3:0] d, e, output reg [3:0] q, r);
    reg [3:0] sent, second;
    always @(posedge clk_a) begin sent <= d; second <= e; end
    always @(posedge clk_b) begin q <= sent; r <= second; end
endmodule
]=])
file(WRITE "${WORK}/waiver_conflict.sdc" [=[
create_clock -name A -period 10 [get_ports clk_a]
create_clock -name B -period 13 [get_ports clk_b]
set_input_delay -clock A 0 [get_ports {d e}]
set_false_path -from [get_clocks A] -to [get_clocks B]
]=])
file(WRITE "${WORK}/first.json" [=[
{"format":"opencdc-waivers","version":1,"waivers":[
  {"id":"W-1","rule":"CDC-*","source":"top.sent","reason":"reviewed"}
]}
]=])
file(WRITE "${WORK}/duplicate.json" [=[
{"format":"opencdc-waivers","version":1,"waivers":[
  {"id":"W-1","rule":"CDC-OUTPUT-CLOCK","reason":"output reviewed"},
  {"id":"W-2","rule":"CDC-*","source":"top.second","reason":"reviewed"}
]}
]=])
file(WRITE "${WORK}/distinct.json" [=[
{"format":"opencdc-waivers","version":1,"waivers":[
  {"id":"W-2","rule":"CDC-*","source":"top.second","reason":"reviewed"}
]}
]=])
set(conflictProject "${WORK}/waiver_conflict.ocdc.json")
function(run_waiver_bundle files expected_rc expected_waivers expected_hits)
    file(WRITE "${conflictProject}"
        "{\"format\":\"opencdc-project\",\"version\":1,\"top\":\"top\",\"language\":\"verilog-2001\",
          \"sources\":[\"waiver_conflict.v\"],\"constraints\":[\"waiver_conflict.sdc\"],\"waivers\":[${files}]}\n")
    execute_process(COMMAND "${EXE}" analyze "${conflictProject}" --quiet --require-clean
        --json "${WORK}/waiver_conflict-report.json" --html "${WORK}/waiver_conflict-report.html"
        RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    file(READ "${WORK}/waiver_conflict-report.json" json)
    string(JSON count LENGTH "${json}" cdc waivers)
    string(JSON hits GET "${json}" summary waivedHits)
    string(JSON passed GET "${json}" acceptance passed)
    if(NOT rc EQUAL expected_rc OR NOT count EQUAL expected_waivers OR NOT hits EQUAL expected_hits)
        message(FATAL_ERROR "Unexpected waiver bundle result: ${files} exit=${rc} waivers=${count} hits=${hits}\n${out}${err}")
    endif()
    if(expected_rc EQUAL 0)
        if(NOT passed)
            message(FATAL_ERROR "Unique waivers did not pass strict CDC")
        endif()
    else()
        string(JSON id GET "${json}" cdc waivers 0 id)
        file(READ "${WORK}/waiver_conflict-report.html" html)
        if(passed OR NOT id STREQUAL "W-2" OR NOT json MATCHES "violating-paths" OR
           NOT html MATCHES "also defined at [^<]*first.json:2:1" OR
           NOT html MATCHES "also defined at [^<]*duplicate.json:2:1")
            message(FATAL_ERROR "The project lost a unique approval or failed to report both conflicting locations")
        endif()
    endif()
endfunction()
run_waiver_bundle([=["first.json","distinct.json"]=] 0 2 2)
run_waiver_bundle([=["first.json","./first.json","distinct.json"]=] 0 2 2)
run_waiver_bundle([=["first.json","duplicate.json"]=] 1 1 1)
run_waiver_bundle([=["duplicate.json","first.json"]=] 1 1 1)

file(SHA256 "${WORK}/first.json" first_before)
file(SHA256 "${WORK}/duplicate.json" duplicate_before)
execute_process(COMMAND "${EXE}" waive "${conflictProject}" --remove W-1
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
file(SHA256 "${WORK}/first.json" first_after)
file(SHA256 "${WORK}/duplicate.json" duplicate_after)
if(NOT rc EQUAL 2 OR NOT err MATCHES "multiple waivers with id 'W-1'" OR
   NOT err MATCHES "first.json:2:1" OR NOT err MATCHES "duplicate.json:2:1" OR
   NOT first_before STREQUAL first_after OR NOT duplicate_before STREQUAL duplicate_after)
    message(FATAL_ERROR "Ambiguous removal should leave both files intact: ${rc} ${out}${err}")
endif()
execute_process(COMMAND "${EXE}" waivers "${conflictProject}" --fail-on invalid
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 4 OR NOT out MATCHES "WAIVER-INVALID")
    message(FATAL_ERROR "Conflicting approvals should be visible in the waiver audit: ${rc} ${out}${err}")
endif()

if(CMAKE_HOST_APPLE)
    set(edit_project "${WORK}/staged-edit.ocdc.json")
    set(edit_waivers "${WORK}/staged-waivers.json")
    set(neighbor "${WORK}/waiver-neighbor.txt")
    file(WRITE "${edit_project}" [=[
{"format":"opencdc-project","version":1,"top":"cdc_advanced","sources":["rtl/cdc_advanced.v"],
 "waivers":["staged-waivers.json"]}
]=])
    file(WRITE "${edit_waivers}" [=[
{"format":"opencdc-waivers","version":1,"waivers":[]}
]=])
    file(WRITE "${neighbor}" "unrelated file\n")
    file(SHA256 "${neighbor}" neighbor_before)
    file(CREATE_LINK "waiver-neighbor.txt" "${edit_waivers}.tmp" SYMBOLIC RESULT tmp_link)
    execute_process(COMMAND "${EXE}" waive "${edit_project}" --id W-Initial --rule CDC-001 --reason initial
        RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    file(SHA256 "${neighbor}" neighbor_after)
    if(NOT rc STREQUAL "0" OR IS_SYMLINK "${edit_waivers}" OR NOT neighbor_before STREQUAL neighbor_after OR
       (tmp_link STREQUAL "0" AND NOT IS_SYMLINK "${edit_waivers}.tmp"))
        message(FATAL_ERROR "Waiver edit changed an unrelated temporary-path neighbor: ${rc}\n${out}${err}")
    endif()

    file(SHA256 "${edit_waivers}" waivers_before)
    execute_process(COMMAND /bin/sh -c [=[trap '' XFSZ; ulimit -f 0 || exit 9; exec "$@"]=]
        sh "${EXE}" waive "${edit_project}" --remove W-Initial
        RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    file(SHA256 "${edit_waivers}" waivers_after)
    if(NOT rc STREQUAL "2" OR NOT err MATCHES "cannot finish writing waiver file" OR
       out MATCHES "removed" OR NOT waivers_before STREQUAL waivers_after)
        message(FATAL_ERROR "Failed waiver removal changed its source file: ${rc}\n${out}${err}")
    endif()

    execute_process(COMMAND /bin/sh -c [=[
        i=1
        workers=""
        while [ "$i" -le 12 ]; do
            "$1" waive "$2" --id "W-Parallel-$i" --rule CDC-001 --reason parallel &
            workers="$workers $!"
            i=$((i + 1))
        done
        failed=0
        for worker in $workers; do
            wait "$worker" || failed=1
        done
        exit "$failed"
    ]=] sh "${EXE}" "${edit_project}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 30)
    file(READ "${edit_waivers}" result)
    string(JSON count LENGTH "${result}" waivers)
    if(NOT rc STREQUAL "0" OR NOT count EQUAL 13)
        message(FATAL_ERROR "Concurrent waiver additions lost records: ${rc}, ${count}\n${out}${err}")
    endif()
    foreach(index RANGE 1 12)
        if(NOT result MATCHES "\"W-Parallel-${index}\"")
            message(FATAL_ERROR "Concurrent waiver W-Parallel-${index} is missing")
        endif()
    endforeach()
    file(GLOB staged "${WORK}/.opencdc-report-*")
    if(staged)
        message(FATAL_ERROR "Waiver edits left staging files: ${staged}")
    endif()

    set(attach_project "${WORK}/attach.ocdc.json")
    set(first_waiver "${WORK}/new-attachment.json")
    set(existing_waiver "${WORK}/existing-attachment.json")
    file(WRITE "${attach_project}" [=[
{"format":"opencdc-project","version":1,"top":"cdc_advanced","sources":["rtl/cdc_advanced.v"]}
]=])
    file(WRITE "${existing_waiver}" [=[
{ "format":"opencdc-waivers", "version":1, "note":"preserve this file as written", "waivers":[] }
]=])
    file(SHA256 "${attach_project}" project_before)
    file(SHA256 "${existing_waiver}" existing_before)
    file(CHMOD "${attach_project}" PERMISSIONS OWNER_READ)
    execute_process(COMMAND "${EXE}" waive "${attach_project}" --file "${first_waiver}"
        --id W-First --rule CDC-001 --reason review RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    file(CHMOD "${attach_project}" PERMISSIONS OWNER_READ OWNER_WRITE)
    if(NOT rc STREQUAL "1" OR NOT err MATCHES "PRJ-WRITE" OR out MATCHES "added" OR EXISTS "${first_waiver}")
        message(FATAL_ERROR "Read-only manifest left a partial attachment: ${rc}\n${out}${err}")
    endif()

    # Allow staging but forbid publishing the manifest, so the waiver update
    # actually needs rollback.
    execute_process(COMMAND /bin/chmod +a "everyone deny delete" "${attach_project}"
        RESULT_VARIABLE acl_rc ERROR_QUIET)
    if(acl_rc STREQUAL "0")
        foreach(target IN ITEMS "${first_waiver}" "${existing_waiver}")
            execute_process(COMMAND "${EXE}" waive "${attach_project}" --file "${target}"
                --id W-First --rule CDC-001 --reason review RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
            if(NOT rc STREQUAL "1" OR NOT err MATCHES "cannot publish project file" OR out MATCHES "added")
                execute_process(COMMAND /bin/chmod -N "${attach_project}")
                message(FATAL_ERROR "Expected manifest publication to fail: ${rc}\n${out}${err}")
            endif()
        endforeach()
        execute_process(COMMAND /bin/chmod -N "${attach_project}")
    endif()
    file(SHA256 "${attach_project}" project_after)
    file(SHA256 "${existing_waiver}" existing_after)
    file(GLOB staged "${WORK}/.opencdc-report-*")
    if(NOT project_before STREQUAL project_after OR NOT existing_before STREQUAL existing_after
       OR EXISTS "${first_waiver}" OR staged)
        message(FATAL_ERROR "A rejected attachment changed the project or waiver files")
    endif()

    file(MAKE_DIRECTORY "${WORK}/attachments-a" "${WORK}/attachments-b")
    execute_process(COMMAND /bin/sh -c [=[
        "$1" waive "$2" --file "$3" --rule CDC-001 --reason first &
        first=$!
        "$1" waive "$2" --file "$4" --rule CDC-001 --reason second &
        second=$!
        failed=0
        wait "$first" || failed=1
        wait "$second" || failed=1
        exit "$failed"
    ]=] sh "${EXE}" "${attach_project}" "${WORK}/attachments-a/a.json" "${WORK}/attachments-b/b.json"
        RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 30)
    file(READ "${attach_project}" result)
    string(JSON count LENGTH "${result}" waivers)
    file(READ "${WORK}/attachments-a/a.json" a)
    file(READ "${WORK}/attachments-b/b.json" b)
    string(JSON first_id GET "${a}" waivers 0 id)
    string(JSON second_id GET "${b}" waivers 0 id)
    if(NOT rc STREQUAL "0" OR NOT count EQUAL 2 OR first_id STREQUAL second_id OR
       NOT result MATCHES "attachments-a/a.json" OR NOT result MATCHES "attachments-b/b.json")
        message(FATAL_ERROR "Concurrent attachments lost a file reference or reused an id: ${rc}\n${out}${err}")
    endif()

    set(shim "${WORK}/interrupt.dylib")
    execute_process(COMMAND /usr/bin/clang -dynamiclib "${CMAKE_CURRENT_LIST_DIR}/WaiverInterruption.c" -o "${shim}"
        RESULT_VARIABLE compile_rc ERROR_VARIABLE compile_err)
    if(NOT compile_rc STREQUAL "0")
        message(FATAL_ERROR "Could not build the interruption test: ${compile_err}")
    endif()
    foreach(point IN ITEMS before-waiver before-project after-project)
        set(interrupted "${WORK}/${point}")
        file(MAKE_DIRECTORY "${interrupted}")
        set(crash_project "${interrupted}/crash.ocdc.json")
        set(crash_waiver "${interrupted}/pending.json")
        file(WRITE "${crash_project}" [=[
{"format":"opencdc-project","version":1,"top":"top","sources":["top.v"],
 "constraints":["top.sdc"]}
]=])
        file(WRITE "${interrupted}/top.v" "module top(input clk, input d, output reg q); always @(posedge clk) q <= d; endmodule\n")
        file(WRITE "${interrupted}/top.sdc" "create_clock -name clk -period 10 [get_ports clk]\nset_input_delay -clock clk 0 [get_ports d]\n")
        file(SHA256 "${crash_project}" crash_before)
        set(phase before)
        set(destination crash.ocdc.json)
        if(point STREQUAL "before-waiver")
            set(destination pending.json)
        elseif(point STREQUAL "after-project")
            set(phase after)
        else()
            file(WRITE "${crash_waiver}" [=[
{"format":"opencdc-waivers","version":1,"waivers":[]}
]=])
        endif()
        execute_process(COMMAND "${CMAKE_COMMAND}" -E env "DYLD_INSERT_LIBRARIES=${shim}"
            "OPENCDC_TEST_INTERRUPT_DESTINATION=${destination}" "OPENCDC_TEST_INTERRUPT_PHASE=${phase}"
            "${EXE}" waive "${crash_project}" --file "${crash_waiver}" --id W-Interrupted --rule CDC-001 --reason review
            RESULT_VARIABLE crash_rc ERROR_VARIABLE crash_err TIMEOUT 20)
        file(GLOB journal "${interrupted}/.opencdc-waiver-attachment-*")
        list(LENGTH journal journal_count)
        if(crash_rc STREQUAL "0" OR NOT journal_count EQUAL 1)
            message(FATAL_ERROR "Interruption at ${point} left no recovery journal: ${crash_rc}\n${crash_err}")
        endif()
        if(point STREQUAL "before-project")
            file(SHA256 "${journal}" journal_before)
            file(SHA256 "${crash_waiver}" published_waiver)
            execute_process(COMMAND "${EXE}" import "${EXAMPLE_DIR}/../vivado_project/demo.xpr"
                --force -o "${crash_project}" RESULT_VARIABLE overwrite
                OUTPUT_VARIABLE overwrite_out ERROR_VARIABLE overwrite_err)
            file(SHA256 "${crash_project}" project_after_import)
            file(SHA256 "${crash_waiver}" waiver_after_import)
            file(SHA256 "${journal}" journal_after_import)
            if(NOT overwrite STREQUAL "1" OR NOT overwrite_err MATCHES "PRJ-RECOVER"
               OR overwrite_out MATCHES "OpenCDC project written"
               OR NOT crash_before STREQUAL project_after_import
               OR NOT published_waiver STREQUAL waiver_after_import
               OR NOT journal_before STREQUAL journal_after_import)
                message(FATAL_ERROR "Import overwrote a pending attachment: ${overwrite}\n${overwrite_out}${overwrite_err}")
            endif()
            file(STRINGS "${journal}" recorded)
            list(GET recorded 0 format)
            list(GET recorded 10 uuid)
            if(format STREQUAL "opencdc-waiver-attachment-2" AND NOT uuid STREQUAL "\"\"")
                file(SHA256 "${crash_waiver}" waiver_before)
                foreach(index IN ITEMS 5 10)
                    set(altered "${recorded}")
                    list(REMOVE_AT altered ${index})
                    list(INSERT altered ${index} "\"ffffffffffffffffffffffffffffffff\"")
                    list(JOIN altered "\n" payload)
                    file(WRITE "${journal}" "${payload}\n")
                    execute_process(COMMAND "${EXE}" waivers "${crash_project}"
                        RESULT_VARIABLE refused OUTPUT_VARIABLE refused_out ERROR_VARIABLE refused_err)
                    file(SHA256 "${crash_project}" still_project)
                    file(SHA256 "${crash_waiver}" still_waiver)
                    if(NOT refused STREQUAL "2" OR NOT refused_err MATCHES "PRJ-RECOVER.*attachment volume changed"
                       OR NOT crash_before STREQUAL still_project OR NOT waiver_before STREQUAL still_waiver
                       OR NOT EXISTS "${journal}")
                        message(FATAL_ERROR "Recovery accepted a different volume: ${refused}\n${refused_out}${refused_err}")
                    endif()
                endforeach()
                # Substitute mount-local device numbers while keeping the
                # recorded filesystem UUIDs and file identities intact.
                foreach(index IN ITEMS 3 4 8 9)
                    list(GET recorded ${index} stamp)
                    string(REGEX REPLACE "^[0-9]+" "0" stamp "${stamp}")
                    list(REMOVE_AT recorded ${index})
                    list(INSERT recorded ${index} "${stamp}")
                endforeach()
                list(JOIN recorded "\n" payload)
                file(WRITE "${journal}" "${payload}\n")
            endif()
        endif()
        execute_process(COMMAND "${EXE}" waivers "${crash_project}"
            RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 20)
        file(GLOB remains "${interrupted}/.opencdc-*")
        if(NOT rc STREQUAL "0" OR remains)
            message(FATAL_ERROR "Recovery at ${point} left a failed or unfinished attachment: ${rc}\n${out}${err}")
        endif()
        if(point STREQUAL "before-waiver")
            file(SHA256 "${crash_project}" crash_after)
            if(NOT crash_before STREQUAL crash_after OR EXISTS "${crash_waiver}")
                message(FATAL_ERROR "Recovery published a waiver that had only been staged")
            endif()
        elseif(NOT out MATCHES "W-Interrupted")
            message(FATAL_ERROR "The recovered project could not see its waiver")
        endif()
    endforeach()

    foreach(point IN ITEMS target-open target-write intermediate-open)
        set(linked "${WORK}/linked-${point}")
        set(actual "${linked}/design/board.ocdc.json")
        set(inner "${linked}/shortcuts/inner.ocdc.json")
        set(outer "${linked}/entry/outer.ocdc.json")
        set(waiver "${linked}/design/waivers.json")
        file(MAKE_DIRECTORY "${linked}/design" "${linked}/shortcuts" "${linked}/entry")
        file(COPY "${WORK}/before-waiver/top.v" "${WORK}/before-waiver/top.sdc" DESTINATION "${linked}/design")
        file(COPY_FILE "${WORK}/before-waiver/crash.ocdc.json" "${actual}")
        file(CREATE_LINK "../design/board.ocdc.json" "${inner}" SYMBOLIC)
        file(CREATE_LINK "../shortcuts/inner.ocdc.json" "${outer}" SYMBOLIC)
        file(SHA256 "${actual}" actual_before)
        set(interrupted "${actual}")
        if(point STREQUAL "intermediate-open")
            set(interrupted "${inner}")
        endif()
        get_filename_component(destination "${interrupted}" NAME)
        get_filename_component(journal_dir "${interrupted}" DIRECTORY)
        execute_process(COMMAND "${CMAKE_COMMAND}" -E env "DYLD_INSERT_LIBRARIES=${shim}"
            "OPENCDC_TEST_INTERRUPT_DESTINATION=${destination}" "OPENCDC_TEST_INTERRUPT_PHASE=before"
            "${EXE}" waive "${interrupted}" --file "${waiver}" --id W-Linked --rule CDC-001 --reason review
            RESULT_VARIABLE interrupted_rc OUTPUT_VARIABLE interrupted_out ERROR_VARIABLE interrupted_err TIMEOUT 20)
        file(GLOB journal "${journal_dir}/.opencdc-waiver-attachment-*")
        list(LENGTH journal journal_count)
        if(interrupted_rc STREQUAL "0" OR NOT journal_count EQUAL 1 OR NOT EXISTS "${waiver}")
            message(FATAL_ERROR "Interruption for ${point} did not publish a recoverable waiver: ${interrupted_rc}\n${interrupted_out}${interrupted_err}")
        endif()

        if(point STREQUAL "target-write")
            execute_process(COMMAND "${EXE}" waive "${outer}" --id W-After --rule CDC-001 --reason review
                RESULT_VARIABLE write_rc OUTPUT_VARIABLE write_out ERROR_VARIABLE write_err TIMEOUT 20)
            if(NOT write_rc STREQUAL "0")
                message(FATAL_ERROR "Writing through a link could not recover the target: ${write_rc}\n${write_out}${write_err}")
            endif()
        endif()
        execute_process(COMMAND "${EXE}" waivers "${outer}"
            RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 20)
        file(GLOB remains "${linked}/design/.opencdc-*" "${linked}/shortcuts/.opencdc-*" "${linked}/entry/.opencdc-*")
        if(NOT rc STREQUAL "0" OR NOT out MATCHES "W-Linked" OR remains OR NOT IS_SYMLINK "${outer}")
            message(FATAL_ERROR "Opening through a link left the ${point} attachment unfinished: ${rc}\n${out}${err}\n${remains}")
        endif()
        file(SHA256 "${actual}" actual_after)
        if(point STREQUAL "intermediate-open")
            if(IS_SYMLINK "${inner}" OR NOT actual_before STREQUAL actual_after)
                message(FATAL_ERROR "Recovery should publish at the intermediate entry and preserve the original target")
            endif()
        elseif(NOT IS_SYMLINK "${inner}" OR actual_before STREQUAL actual_after)
            message(FATAL_ERROR "Recovery should publish at the target and preserve both links")
        endif()
        if(point STREQUAL "target-write" AND NOT out MATCHES "W-After")
            message(FATAL_ERROR "The later write did not preserve both waivers")
        endif()
    endforeach()

    set(alias_work "${WORK}/case-alias")
    file(MAKE_DIRECTORY "${alias_work}")
    file(COPY "${WORK}/before-waiver/top.v" "${WORK}/before-waiver/top.sdc" DESTINATION "${alias_work}")
    file(COPY_FILE "${WORK}/before-waiver/crash.ocdc.json" "${alias_work}/actual.ocdc.json")
    file(CREATE_LINK actual.ocdc.json "${alias_work}/Alias.ocdc.json" SYMBOLIC RESULT alias_link)
    if(alias_link STREQUAL "0" AND IS_SYMLINK "${alias_work}/alias.ocdc.json")
        execute_process(COMMAND "${CMAKE_COMMAND}" -E env "DYLD_INSERT_LIBRARIES=${shim}"
            "OPENCDC_TEST_INTERRUPT_DESTINATION=Alias.ocdc.json" "OPENCDC_TEST_INTERRUPT_PHASE=before"
            "${EXE}" waive "${alias_work}/Alias.ocdc.json" --file "${alias_work}/pending.json"
            --id W-Alias --rule CDC-001 --reason review RESULT_VARIABLE rc ERROR_VARIABLE err TIMEOUT 20)
        file(GLOB alias_journal "${alias_work}/.opencdc-waiver-attachment-*")
        if(rc STREQUAL "0" OR NOT alias_journal)
            message(FATAL_ERROR "Could not create an interrupted symbolic alias: ${rc}\n${err}")
        endif()
        file(SHA256 "${alias_work}/actual.ocdc.json" actual_before)
        execute_process(COMMAND "${EXE}" import "${EXAMPLE_DIR}/../vivado_project/demo.xpr"
            --force -o "${alias_work}/alias.ocdc.json" RESULT_VARIABLE rc ERROR_VARIABLE err)
        if(NOT rc STREQUAL "1" OR NOT err MATCHES "PRJ-RECOVER" OR NOT IS_SYMLINK "${alias_work}/Alias.ocdc.json")
            message(FATAL_ERROR "A case variant bypassed the manifest guard: ${rc}\n${err}")
        endif()
        execute_process(COMMAND "${EXE}" waivers "${alias_work}/alias.ocdc.json"
            RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
        file(SHA256 "${alias_work}/actual.ocdc.json" actual_after)
        file(GLOB remains "${alias_work}/.opencdc-*")
        if(NOT rc STREQUAL "0" OR NOT out MATCHES "W-Alias" OR remains OR
           NOT actual_before STREQUAL actual_after)
            message(FATAL_ERROR "Could not recover through the case variant: ${rc}\n${out}${err}")
        endif()
    endif()
endif()
