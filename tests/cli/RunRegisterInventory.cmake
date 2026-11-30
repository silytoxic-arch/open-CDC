cmake_minimum_required(VERSION 3.25)

file(MAKE_DIRECTORY "${WORK}")
set(inventory "${WORK}/registers.jsonl")
set(report "${WORK}/result.json")
file(WRITE "${inventory}" "old inventory")
execute_process(COMMAND "${EXE}" analyze "${PROJECT}" --quiet --require-clean
        --registers-jsonl "${inventory}" --json "${report}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(NOT rc STREQUAL "5" OR NOT stdout MATCHES "Registers: 15 record")
    message(FATAL_ERROR "expected an inventory and exit 5, got ${rc}\n${stdout}${stderr}")
endif()
file(STRINGS "${inventory}" lines ENCODING UTF-8)
list(LENGTH lines line_count)
list(GET lines 0 header)
list(GET lines -1 end)
string(JSON format GET "${header}" format)
string(JSON header_count GET "${header}" registerCount)
string(JSON end_record GET "${end}" record)
string(JSON end_count GET "${end}" registerCount)
if(NOT format STREQUAL "opencdc-register-inventory" OR NOT line_count EQUAL 17 OR
   NOT header_count EQUAL 15 OR NOT end_record STREQUAL "end" OR NOT end_count EQUAL 15)
    message(FATAL_ERROR "register inventory is incomplete")
endif()
file(SHA256 "${inventory}" digest)
execute_process(COMMAND "${EXE}" analyze "${PROJECT}" --quiet
        --registers-jsonl registers.jsonl --json "${inventory}"
    WORKING_DIRECTORY "${WORK}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
file(SHA256 "${inventory}" digest_after_collision)
if(NOT rc STREQUAL "2" OR NOT stderr MATCHES "must use a separate output file" OR
   NOT digest_after_collision STREQUAL digest)
    message(FATAL_ERROR "expected output collision to preserve the inventory, got ${rc}\n${stdout}${stderr}")
endif()

file(REMOVE "${WORK}/collision.jsonl")
execute_process(COMMAND "${EXE}" analyze "${PROJECT}" --quiet
        --registers-jsonl collision.jsonl --json "${WORK}/collision.jsonl"
    WORKING_DIRECTORY "${WORK}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(NOT rc STREQUAL "2" OR NOT stderr MATCHES "must use a separate output file" OR
   EXISTS "${WORK}/collision.jsonl")
    message(FATAL_ERROR "expected output collision to be rejected before writing, got ${rc}\n${stdout}${stderr}")
endif()
