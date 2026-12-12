file(MAKE_DIRECTORY "${WORK}")
file(COPY "${CMAKE_CURRENT_LIST_DIR}/../reference/project-paths/" DESTINATION "${WORK}")
function(check name expected)
    foreach(mode normal strict)
        set(args)
        if(mode STREQUAL "strict")
            list(APPEND args --require-clean)
        endif()
        execute_process(COMMAND "${EXE}" analyze "${WORK}/${name}.ocdc.json" --quiet ${args}
            RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 15)
        if(NOT "${rc}" STREQUAL "${expected}")
            message(FATAL_ERROR "${name}/${mode}: returned ${rc}, expected ${expected}: ${out}${err}")
        endif()
        if(expected EQUAL 2)
            string(FIND "${err}" "NUL" nul)
            if(nul LESS 0)
                message(FATAL_ERROR "${name}/${mode}: missing invalid path diagnostic: ${out}${err}")
            endif()
        endif()
    endforeach()
endfunction()
check(clean 0)
file(WRITE "${WORK}/source.ocdc.json" [=[
{"format":"opencdc-project","version":1,"top":"top","sources":["crossing.v\u0000ignored"],"constraints":["clocks.sdc"]}
]=])
check(source 2)
file(WRITE "${WORK}/source_object.ocdc.json" [=[
{"format":"opencdc-project","version":1,"top":"top","sources":[{"file":"crossing.v\u0000ignored","library":"work"}],"constraints":["clocks.sdc"]}
]=])
check(source_object 2)
file(WRITE "${WORK}/constraint.ocdc.json" [=[
{"format":"opencdc-project","version":1,"top":"top","sources":["crossing.v"],"constraints":["clocks.sdc\u0000ignored"]}
]=])
check(constraint 2)
file(WRITE "${WORK}/constraint_object.ocdc.json" [=[
{"format":"opencdc-project","version":1,"top":"top","sources":["crossing.v"],"constraints":[{"file":"clocks.sdc\u0000ignored","ref":"top"}]}
]=])
check(constraint_object 2)
set(template [=[
{"format":"opencdc-project","version":1,"top":"top","sources":["crossing.v"],"constraints":["clocks.sdc"],"@FIELD@":[".\u0000ignored"]}
]=])
foreach(field includeDirs waivers tclSourceDirs vivadoIpClockConfigs vivadoClockReports ipRepositories)
    string(REPLACE "@FIELD@" "${field}" text "${template}")
    file(WRITE "${WORK}/${field}.ocdc.json" "${text}")
    check(${field} 2)
endforeach()
check(list 2)
