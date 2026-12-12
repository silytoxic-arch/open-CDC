# opencdc waivers: a project (in WORK) using the cdc_advanced example sources
# with an active, an unused, an expired and an invalid waiver.
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
set(src "${EXAMPLE_DIR}/rtl")
file(WRITE "${WORK}/p.ocdc.json" "{\"format\": \"opencdc-project\", \"version\": 1, \"name\": \"audit\", \"top\": \"cdc_advanced\",
 \"sources\": [\"${src}/sync_2ff.v\", \"${src}/sync_vec.v\", \"${src}/rst_sync.v\", \"${src}/pulse_sync.v\",
               \"${src}/gray_fifo.v\", \"${src}/handshake.v\", \"${src}/cdc_advanced.v\"],
 \"constraints\": [\"${EXAMPLE_DIR}/constraints/cdc_advanced.sdc\"], \"waivers\": [\"w.json\"]}\n")
file(WRITE "${WORK}/w.json" "{\"format\": \"opencdc-waivers\", \"version\": 1, \"waivers\": [
 {\"id\": \"W-OK\", \"rule\": \"CDC-007\", \"source\": \"cdc_advanced.a_kick\", \"reason\": \"level\"},
 {\"id\": \"W-STALE\", \"rule\": \"CDC-007\", \"source\": \"cdc_advanced.nosuch\", \"reason\": \"renamed signal\"},
 {\"id\": \"W-OLD\", \"rule\": \"CDC-008\", \"reason\": \"old\", \"expires\": \"2020-01-01\"},
 {\"id\": \"W-BAD\", \"rule\": \"CDC-001\"}]}\n")
set(project "${WORK}/p.ocdc.json")

function(run expected_rc)
    execute_process(COMMAND "${EXE}" waivers "${project}" ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    message("---- waivers ${ARGN} ----\n${out}${err}")
    if(NOT rc EQUAL ${expected_rc})
        message(FATAL_ERROR "exit code ${rc}, expected ${expected_rc}")
    endif()
    set(out "${out}${err}" PARENT_SCOPE)
endfunction()

run(0)
foreach(re "Waivers : 3 from 1 file\\(s\\): 1 active, 0 expiring, 1 unused, 1 expired; 1 invalid"
           "W-OK \\[active\\] uses=1 rule=CDC-007 source=cdc_advanced.a_kick"
           "W-STALE \\[unused\\] uses=0" "W-OLD \\[expired\\] uses=0 rule=CDC-008 expires=2020-01-01"
           "WAIVER-INVALID[^\n]*W-BAD" "Audit   : passed")
    if(NOT out MATCHES "${re}")
        message(FATAL_ERROR "output does not match ${re}")
    endif()
endforeach()
run(4 --fail-on unused)
if(NOT out MATCHES "Audit   : FAILED \\(unused\\)")
    message(FATAL_ERROR "no FAILED (unused)")
endif()
run(0 --fail-on expiring) # negative: nothing expires soon
run(4 --fail-on invalid,expired --json "${WORK}/audit.json")
if(NOT out MATCHES "FAILED \\(invalid, expired\\)") # in --fail-on order
    message(FATAL_ERROR "no FAILED (invalid, expired)")
endif()
file(READ "${WORK}/audit.json" j)
string(JSON n LENGTH "${j}" waivers)
string(JSON s1 GET "${j}" waivers 1 state)
string(JSON inv GET "${j}" invalid)
if(NOT n EQUAL 3 OR NOT s1 STREQUAL "unused" OR NOT inv EQUAL 1)
    message(FATAL_ERROR "audit.json: ${n} waivers, second ${s1}, invalid ${inv}")
endif()
run(2 --fail-on bogus) # negative: unknown state
message("opencdc waivers: ok")

file(READ "${WORK}/p.ocdc.json" audit_project_text)
file(WRITE "${WORK}/w-reviewed.json" [==[
{"format":"opencdc-waivers","version":1,"waivers":[
  {"id":"W-OK","rule":"CDC-007","source":"cdc_advanced.a_kick","reason":"reviewed level"}
]}
]==])
string(JSON complete SET "${audit_project_text}" waivers [==[["w-reviewed.json"]]==])
file(WRITE "${WORK}/p-complete.ocdc.json" "${complete}")
set(project "${WORK}/p-complete.ocdc.json")
run(0 --fail-on unused,invalid --json "${WORK}/complete-audit.json")
if(NOT out MATCHES "W-OK \\[active\\] uses=1" OR NOT out MATCHES "Audit   : passed")
    message(FATAL_ERROR "A complete audit must report uses without requiring a clean CDC verdict")
endif()

file(SHA256 "${WORK}/w-reviewed.json" waiver_hash)
run(2 --json "${WORK}/w-reviewed.json")
file(SHA256 "${WORK}/w-reviewed.json" waiver_after)
if(NOT out MATCHES "would overwrite project input" OR out MATCHES "Audit   :" OR
   NOT waiver_hash STREQUAL waiver_after)
    message(FATAL_ERROR "An audit export must preserve its waiver file and suppress the audit verdict")
endif()

string(JSON partial SET "${complete}" constraints "[\"${EXAMPLE_DIR}/constraints/cdc_advanced.sdc\",\"missing.sdc\"]")
file(WRITE "${WORK}/p-partial.ocdc.json" "${partial}")
set(project "${WORK}/p-partial.ocdc.json")
file(REMOVE "${WORK}/partial-audit.json")
run(1 --fail-on unused,invalid --json "${WORK}/partial-audit.json")
if(NOT out MATCHES "missing.sdc[^\\n]*error\\[CON-OPEN\\]" OR NOT out MATCHES "could not verify waiver uses" OR
   out MATCHES "Audit   :|uses=|Waivers :" OR EXISTS "${WORK}/partial-audit.json")
    message(FATAL_ERROR "A partial result must surface the constraint error and suppress the audit verdict and counts")
endif()

string(JSON partial_invalid SET "${partial}" waivers [==[["w.json"]]==])
file(WRITE "${WORK}/p-partial-invalid.ocdc.json" "${partial_invalid}")
set(project "${WORK}/p-partial-invalid.ocdc.json")
run(1 --fail-on invalid)
if(NOT out MATCHES "CON-OPEN" OR NOT out MATCHES "WAIVER-INVALID" OR out MATCHES "Audit   :")
    message(FATAL_ERROR "Analysis errors must take precedence even when a waiver error also matches --fail-on invalid")
endif()

file(WRITE "${WORK}/broken.v" "module cdc_advanced(\n")
string(JSON broken SET "${complete}" sources [==[["broken.v"]]==])
file(WRITE "${WORK}/p-broken.ocdc.json" "${broken}")
set(project "${WORK}/p-broken.ocdc.json")
file(REMOVE "${WORK}/broken-audit.json")
run(1 --json "${WORK}/broken-audit.json")
if(NOT out MATCHES "error\\[FE-" OR NOT out MATCHES "could not verify waiver uses" OR
   out MATCHES "Audit   :|Waivers :" OR EXISTS "${WORK}/broken-audit.json")
    message(FATAL_ERROR "A failed frontend must report the HDL diagnostics and suppress the audit")
endif()
