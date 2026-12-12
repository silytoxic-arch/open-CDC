string(RANDOM LENGTH 12 ALPHABET "0123456789abcdef" suffix)
set(run "${WORK}/run-${suffix}")
file(MAKE_DIRECTORY "${run}")

function(check_history marker)
    execute_process(COMMAND "${EXE}" --recent-projects-test "${run}/history.plist" "${GOWIN}"
        --gowin-netlist "Gowin Source/a.vo" --gowin-netlist "Gowin Source/b.vo"
        RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 30)
    if(NOT rc STREQUAL "0" OR NOT out MATCHES "${marker}")
        message(FATAL_ERROR "Recent projects test failed (${rc})\n${out}${err}")
    endif()
    message(STATUS "${out}")
endfunction()

check_history("Verified successful project opens and saves populate a bounded recent menu")
file(REMOVE "${run}/linked & recent.ocdc.json")
check_history("Verified relaunch restores recent projects and the selected Gowin netlists")
check_history("Verified cleared project history stays empty after relaunch")
file(REMOVE_RECURSE "${run}")
