file(MAKE_DIRECTORY "${WORK}/lists")
file(COPY "${EXAMPLE_DIR}/rtl" "${EXAMPLE_DIR}/constraints" DESTINATION "${WORK}")
file(READ "${EXAMPLE_DIR}/smoke.ocdc.json" manifest)
string(JSON manifest SET "${manifest}" sources "[\"project.f\"]")
file(WRITE "${WORK}/project.f" "-f lists/rtl.f\n")
file(WRITE "${WORK}/lists/rtl.f"
    "../rtl/sync_2ff.v\n../rtl/tx_domain.v\n../rtl/rx_domain.v\n../rtl/top.v\n")
set(project "${WORK}/file-list.ocdc.json")
file(WRITE "${project}" "${manifest}")
execute_process(COMMAND "${EXE}" --project-file-open-test "${project}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 60)
if(NOT rc STREQUAL "0" OR
   NOT out MATCHES "Verified startup, running, modal, and recoverable macOS project file-open events")
    message(FATAL_ERROR "File-list project open test failed (${rc})\n${out}${err}")
endif()
message(STATUS "${out}")
