cmake_minimum_required(VERSION 3.24)
find_package(Git REQUIRED)

string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef token)
set(root "${WORK}/${token}")
set(parent "${root}/parent repository")
set(archive "${parent}/nested archive")
set(checkout "${parent}/nested checkout")
set(incompatible "${parent}/incompatible archive")
set(patches "${root}/third_party/patches")
file(MAKE_DIRECTORY "${archive}" "${checkout}" "${incompatible}" "${patches}")

foreach(repo IN ITEMS "${parent}" "${checkout}")
    execute_process(COMMAND "${GIT_EXECUTABLE}" init --quiet "${repo}" COMMAND_ERROR_IS_FATAL ANY)
endforeach()
foreach(dir IN ITEMS "${parent}" "${archive}" "${checkout}" "${incompatible}")
    file(WRITE "${dir}/bounds.txt" "original bounds\n")
    file(WRITE "${dir}/types.txt" "original types\n")
endforeach()
file(WRITE "${incompatible}/types.txt" "incompatible types\n")

file(WRITE "${patches}/sample-0001-update.patch" [=[
diff --git a/bounds.txt b/bounds.txt
--- a/bounds.txt
+++ b/bounds.txt
@@ -1 +1 @@
-original bounds
+patched bounds
diff --git a/types.txt b/types.txt
--- a/types.txt
+++ b/types.txt
@@ -1 +1 @@
-original types
+patched types
]=])
file(WRITE "${root}/Apply.cmake" [=[
cmake_minimum_required(VERSION 3.24)
include("${LOADER}")
opencdc_apply_patches("${DEPENDENCY_DIR}" sample)
]=])

function(run_loader dir)
    execute_process(
        COMMAND ${ARGN} "${CMAKE_COMMAND}"
            "-DPROJECT_SOURCE_DIR=${root}"
            "-DLOADER=${LOADER}"
            "-DGIT_EXECUTABLE=${GIT_EXECUTABLE}"
            "-DDEPENDENCY_DIR=${dir}"
            -P "${root}/Apply.cmake"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    set(loader_result "${result}" PARENT_SCOPE)
    set(loader_log "${output}${error}" PARENT_SCOPE)
endfunction()

foreach(dir IN ITEMS "${archive}" "${checkout}")
    if(dir STREQUAL checkout)
        run_loader("${dir}" "${CMAKE_COMMAND}" -E env "GIT_DIR=${parent}/.git" "GIT_WORK_TREE=${parent}")
    else()
        run_loader("${dir}")
    endif()
    file(READ "${dir}/bounds.txt" bounds)
    file(READ "${dir}/types.txt" types)
    if(NOT loader_result STREQUAL "0" OR NOT bounds STREQUAL "patched bounds\n" OR NOT types STREQUAL "patched types\n")
        message(FATAL_ERROR "Expected both files to be patched in ${dir}\n${loader_log}")
    endif()

    run_loader("${dir}" "${CMAKE_COMMAND}" -E env "GIT_DIR=${parent}/.git" "GIT_WORK_TREE=${parent}")
    file(READ "${dir}/bounds.txt" bounds)
    file(READ "${dir}/types.txt" types)
    if(NOT loader_result STREQUAL "0" OR loader_log MATCHES "Applied sample" OR
       NOT bounds STREQUAL "patched bounds\n" OR NOT types STREQUAL "patched types\n")
        message(FATAL_ERROR "Expected the already-patched dependency to pass with inherited Git settings\n${loader_log}")
    endif()
endforeach()

run_loader("${incompatible}")
file(READ "${incompatible}/bounds.txt" bounds)
file(READ "${incompatible}/types.txt" types)
if(loader_result STREQUAL "0" OR NOT loader_log MATCHES "cannot apply sample-0001-update.patch" OR
   NOT bounds STREQUAL "original bounds\n" OR NOT types STREQUAL "incompatible types\n")
    message(FATAL_ERROR "Expected an incompatible patch to fail without changing either file\n${loader_log}")
endif()

file(READ "${parent}/bounds.txt" parent_bounds)
file(READ "${parent}/types.txt" parent_types)
if(NOT parent_bounds STREQUAL "original bounds\n" OR NOT parent_types STREQUAL "original types\n" OR
   EXISTS "${archive}/.git")
    message(FATAL_ERROR "Patching must leave the containing repository and archive metadata alone")
endif()
file(REMOVE_RECURSE "${root}")
