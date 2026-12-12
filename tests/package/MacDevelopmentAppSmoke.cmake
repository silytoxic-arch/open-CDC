cmake_minimum_required(VERSION 3.25)
if(NOT DEFINED WORK OR NOT DEFINED DEPLOY)
    message(FATAL_ERROR "WORK and DEPLOY are required")
endif()
file(REMOVE_RECURSE "${WORK}")
set(output "${WORK}/published")
set(work_root "${WORK}/temporary staging")
set(override_root "${WORK}/override staging")
file(MAKE_DIRECTORY "${work_root}" "${override_root}")

# Build small, signed file-system fixtures. The injected verifier never launches them.
function(make_bundle path revision)
    file(MAKE_DIRECTORY "${path}/Contents/Resources" "${path}/Contents/MacOS" "${path}/Contents/PlugIns/platforms")
    file(COPY /usr/bin/true DESTINATION "${path}/Contents/MacOS")
    file(RENAME "${path}/Contents/MacOS/true" "${path}/Contents/MacOS/OpenCDC")
    file(COPY /usr/bin/true DESTINATION "${path}/Contents/PlugIns/platforms")
    set(plugin "${path}/Contents/PlugIns/platforms/libqcocoa.dylib")
    file(RENAME "${path}/Contents/PlugIns/platforms/true" "${plugin}")
    file(WRITE "${path}/Contents/Info.plist" [=[<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>OpenCDC</string>
<key>CFBundleIdentifier</key><string>org.opencdc.deployment-test</string>
<key>CFBundlePackageType</key><string>APPL</string>
</dict></plist>
]=])
    file(WRITE "${path}/Contents/Resources/revision" "${revision}")
    execute_process(COMMAND /usr/bin/codesign --force --sign - "${plugin}" COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND /usr/bin/codesign --force --sign - "${path}" COMMAND_ERROR_IS_FATAL ANY)
endfunction()

make_bundle("${output}/OpenCDC.app" "previous")
make_bundle("${WORK}/fixture/OpenCDC.app" "candidate")
file(WRITE "${WORK}/install/cmake_install.cmake" [=[
file(COPY "${CMAKE_CURRENT_LIST_DIR}/../fixture/OpenCDC.app" DESTINATION "${CMAKE_INSTALL_PREFIX}")
]=])
file(WRITE "${WORK}/broken/cmake_install.cmake" [=[
file(WRITE "${CMAKE_INSTALL_PREFIX}/incomplete" "partial installation")
message(FATAL_ERROR "deliberate fixture installation failure")
]=])
file(WRITE "${WORK}/verify.sh" [=[#!/bin/bash
set -eu
work=$(cd -- "$(dirname -- "$0")" && pwd -P)
test "$(cat "$1/Contents/Resources/revision")" = candidate
test "$(cat "$work/published/OpenCDC.app/Contents/Resources/revision")" = previous
test "$TMPDIR" = "$(dirname -- "$1")"
test "$(dirname -- "$TMPDIR")" = "$(cat "$work/verify-parent")"
printf '%s\n' 'Fixture inspected before publish'
exit "$(cat "$work/verify-exit")"
]=])

function(assert_state revision)
    file(READ "${output}/OpenCDC.app/Contents/Resources/revision" actual)
    file(GLOB leftover_work "${work_root}/opencdc-macos.*" "${override_root}/opencdc-macos.*")
    if(NOT actual STREQUAL revision OR leftover_work OR
       EXISTS "${output}/.opencdc-staging" OR EXISTS "${output}/.opencdc-previous.app")
        message(FATAL_ERROR "Expected ${revision} and empty staging after deployment, found ${actual} and '${leftover_work}'")
    endif()
    execute_process(COMMAND /usr/bin/codesign --verify --deep --strict "${output}/OpenCDC.app" COMMAND_ERROR_IS_FATAL ANY)
endfunction()

function(deploy dir expected_status expected_log configured_workspace workspace expected_parent)
    file(REAL_PATH "${expected_parent}" expected_parent)
    file(WRITE "${WORK}/verify-parent" "${expected_parent}")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env "OPENCDC_MACOS_STAGING_ROOT=${workspace}"
        "${CMAKE_COMMAND}" "-DGUI_BUILD_DIR=${WORK}/${dir}" "-DAPP_OUTPUT_DIR=${output}"
        -DAPP_CONFIG=Release -DAPP_COMPONENT=OpenCDC "-DAPP_STAGING_ROOT=${configured_workspace}"
        "-DAPP_STARTUP_CHECK=${WORK}/verify.sh" -P "${DEPLOY}"
        RESULT_VARIABLE status OUTPUT_VARIABLE log ERROR_VARIABLE errors)
    if(NOT status STREQUAL expected_status OR NOT "${log}${errors}" MATCHES "${expected_log}")
        message(FATAL_ERROR "Unexpected deployment result ${status}:\n${log}${errors}")
    endif()
endfunction()

file(RENAME "${output}/OpenCDC.app" "${output}/.opencdc-previous.app")
deploy(broken 1 "deliberate fixture installation failure" "" "" "${output}")
assert_state(previous)
file(WRITE "${WORK}/verify-exit" "1")
deploy(install 1 "did not pass the startup check \\(1\\)" "${work_root}" "" "${work_root}")
assert_state(previous)
file(WRITE "${WORK}/verify-exit" "2")
deploy(install 1 "did not pass the startup check \\(2\\)" "${work_root}" "${override_root}" "${override_root}")
assert_state(previous)
file(WRITE "${WORK}/verify-exit" "0")
deploy(install 0 "Fixture inspected before publish" "${work_root}" "" "${work_root}")
assert_state(candidate)
file(REMOVE_RECURSE "${WORK}")
