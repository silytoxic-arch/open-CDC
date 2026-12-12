include(Catch)

set(_opencdc_test_work "${CMAKE_CURRENT_BINARY_DIR}")
if(DEFINED _opencdc_macos_scratch_dir)
    set(_opencdc_test_work "${_opencdc_macos_scratch_dir}/tests")
    file(MAKE_DIRECTORY "${_opencdc_test_work}")
endif()

add_executable(opencdc_tests
    TestUtil.h
    core/test_diagnostic.cpp
    core/test_id_result.cpp
    core/test_text_encoding.cpp
    core/test_zip.cpp
    ir/test_ir.cpp
    ir_extract/test_ir_extract.cpp
    graph/test_design_view.cpp
    constraints/test_sdc.cpp
    constraints/test_nextpnr.cpp
    clock/test_clock.cpp
    cdc/CdcTestUtil.h
    cdc/test_cdc.cpp
    cdc/test_cdc_advanced.cpp
    cdc/test_consumer_bit_index.cpp
    cdc/test_output_expression_audit.cpp
    schematic/test_schematic.cpp
    DesignUtil.h
    engine/test_project_config.cpp
    engine/test_adi_patterns.cpp
    engine/test_analysis_session.cpp
    engine/test_waivers.cpp
    engine/test_report.cpp
    engine/test_sdc_suggest.cpp
    engine/test_vivado_clocks.cpp
    engine/test_clock_pairs.cpp
    engine/test_vivado_project.cpp
    engine/test_quartus_project.cpp
    engine/test_gowin_project.cpp
    engine/test_diamond_project.cpp
    engine/test_yaml.cpp
    engine/test_fusesoc_project.cpp
    engine/test_file_list.cpp
    frontend/test_slang_frontend.cpp
    frontend/test_primitives.cpp
    frontend/test_quartus_compat.cpp
    frontend/test_defparam.cpp
    frontend/test_sv_interfaces.cpp
    frontend/test_encoding.cpp
    frontend/test_xci.cpp
    frontend/test_block_design.cpp
    vhdl/test_vhdl_parser.cpp
    vhdl/test_vhdl_elab.cpp
    vhdl/test_vhdl_mixed.cpp
    vhdl/test_vhdl_records.cpp)

if(APPLE)
    target_sources(opencdc_tests PRIVATE engine/test_invalid_output_paths.cpp)
endif()

target_link_libraries(opencdc_tests PRIVATE
    opencdc_vhdl
    opencdc_engine
    opencdc_ir
    opencdc_clock
    opencdc_rules
    opencdc_schematic
    nlohmann_json::nlohmann_json
    Catch2::Catch2WithMain)
if(TARGET opencdc_project_input)
    target_sources(opencdc_tests PRIVATE gui/test_project_input_read.cpp)
    target_link_libraries(opencdc_tests PRIVATE opencdc_project_input)
endif()

target_compile_definitions(opencdc_tests PRIVATE
    OPENCDC_EXAMPLES_DIR="${PROJECT_SOURCE_DIR}/examples"
    OPENCDC_TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
opencdc_set_warnings(opencdc_tests)

catch_discover_tests(opencdc_tests
    TEST_PREFIX "unit."
    DISCOVERY_MODE PRE_TEST)

# ---- CLI end-to-end tests (check exit code AND output) ----
set(_smoke_project "${PROJECT_SOURCE_DIR}/examples/smoke/smoke.ocdc.json")
function(opencdc_cli_test name expected_rc expected_regex)
    add_test(NAME cli.${name}
        COMMAND ${CMAKE_COMMAND}
            "-DEXE=$<TARGET_FILE:opencdc>"
            "-DARGS=${ARGN}"
            "-DEXPECTED_RC=${expected_rc}"
            "-DEXPECTED_REGEX=${expected_regex}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunCli.cmake")
endfunction()

opencdc_cli_test(version 0 "opencdc ${PROJECT_VERSION}" --version)
add_test(NAME cli.project_paths
    COMMAND ${CMAKE_COMMAND} "-DEXE=$<TARGET_FILE:opencdc>" "-DWORK=${_opencdc_test_work}/project_paths"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunProjectPaths.cmake")
add_test(NAME cli.project_fields
    COMMAND ${CMAKE_COMMAND} "-DEXE=$<TARGET_FILE:opencdc>" "-DWORK=${_opencdc_test_work}/project_fields"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunProjectFields.cmake")
add_test(NAME cli.protocol_review
    COMMAND ${CMAKE_COMMAND} "-DEXE=$<TARGET_FILE:opencdc>" "-DWORK=${_opencdc_test_work}/protocol_review"
        "-DSMOKE=${_smoke_project}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunProtocolReview.cmake")
add_test(NAME cli.reset_internal_readers
    COMMAND ${CMAKE_COMMAND} "-DEXE=$<TARGET_FILE:opencdc>" "-DWORK=${_opencdc_test_work}/reset_internal_readers"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunResetInternalReaders.cmake")
set_tests_properties(cli.reset_internal_readers PROPERTIES FIXTURES_SETUP reset_internal_reader_projects)
add_test(NAME cli.multistage_output
    COMMAND ${CMAKE_COMMAND} "-DEXE=$<TARGET_FILE:opencdc>" "-DWORK=${_opencdc_test_work}/multistage_output"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunMultistageOutput.cmake")
set_tests_properties(cli.multistage_output PROPERTIES FIXTURES_SETUP multistage_output_projects)
add_test(NAME cli.lowered_output_depth
    COMMAND ${CMAKE_COMMAND} "-DEXE=$<TARGET_FILE:opencdc>" "-DWORK=${_opencdc_test_work}/lowered_output_depth"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunLoweredOutputDepth.cmake")
set_tests_properties(cli.lowered_output_depth PROPERTIES FIXTURES_SETUP lowered_output_projects)
add_test(NAME cli.single_stage_acceptance
    COMMAND ${CMAKE_COMMAND} "-DEXE=$<TARGET_FILE:opencdc>" "-DWORK=${_opencdc_test_work}/single_stage_acceptance"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunSingleStageAcceptance.cmake")
set_tests_properties(cli.single_stage_acceptance PROPERTIES FIXTURES_SETUP single_stage_projects)
add_test(NAME cli.strict_cdc_check
    COMMAND ${CMAKE_COMMAND}
        "-DEXE=$<TARGET_FILE:opencdc>"
        "-DWORK=${_opencdc_test_work}/strict_cdc_check"
        "-DHAS_TCL_REGEXP=${APPLE}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunAcceptance.cmake")
opencdc_cli_test(analyze_smoke 0 "Top     : top.*Instances: 8.*CDC     : 7 crossing path.*Rules   : 0 error violation.*1 path\\(s\\) at potential risk, 5 path\\(s\\) need review"
    analyze ${_smoke_project})
opencdc_cli_test(analyze_strict_review 5 "Strict CDC check: failed.*paths-need-review: 4.*paths-at-risk: 1"
    analyze ${_smoke_project} --require-clean --quiet)
opencdc_cli_test(analyze_strict_violations 3 "Strict CDC check: failed.*unknown-clock-crossings: 1.*violating-paths: 7"
    analyze ${PROJECT_SOURCE_DIR}/examples/cdc_rules/cdc_rules.ocdc.json --require-clean --quiet)
opencdc_cli_test(analyze_json 0 "JSON    : "
    analyze ${_smoke_project} --quiet --json ${_opencdc_test_work}/smoke_result.json)
add_test(NAME cli.quiet_clock_summary
    COMMAND ${CMAKE_COMMAND}
        "-DEXE=$<TARGET_FILE:opencdc>"
        "-DWORK=${_opencdc_test_work}/quiet_clock_summary"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunQuiet.cmake")
opencdc_cli_test(analyze_cdc_rules 3
    "CDC     : 12 crossing path.*Rules   : 5 error violation.*CDC-001.*CDC-004.*CDC-010.*Synchronizer structures:.*toggle"
    analyze ${PROJECT_SOURCE_DIR}/examples/cdc_rules/cdc_rules.ocdc.json)
opencdc_cli_test(missing_project 2 "PRJ-OPEN"
    analyze ${_opencdc_test_work}/does_not_exist.ocdc.json)
opencdc_cli_test(analyze_cdc_advanced 3
    "CDC     : 16 crossing path.*11 synchronizer structure.*CDC-006.*async-fifo.*CDC-005.*CDC-007.*CDC-008.*CDC-004.*CDC-009.*S0 async-fifo.*S1 handshake"
    analyze ${PROJECT_SOURCE_DIR}/examples/cdc_advanced/cdc_advanced.ocdc.json)
opencdc_cli_test(analyze_schematics 3 "Schematics: 16 SVG file\\(s\\)"
    analyze ${PROJECT_SOURCE_DIR}/examples/cdc_advanced/cdc_advanced.ocdc.json -q
    --schematic-dir ${_opencdc_test_work}/schematics)
opencdc_cli_test(analyze_waived 3 "Waiver application \\([0-9.]+ s\\) - 2 waiver\\(s\\).*3 rule hit\\(s\\) waived.*waived by W-CFG"
    analyze ${PROJECT_SOURCE_DIR}/examples/cdc_advanced/cdc_advanced_waived.ocdc.json)
opencdc_cli_test(analyze_reports 3 "HTML    : .*report.html.*CSV     : .*paths.csv, violations.csv, waivers.csv, outputs.csv"
    analyze ${PROJECT_SOURCE_DIR}/examples/cdc_advanced/cdc_advanced_waived.ocdc.json -q
    --html ${_opencdc_test_work}/report/report.html --csv ${_opencdc_test_work}/report)
opencdc_cli_test(no_subcommand 2 "")
opencdc_cli_test(analyze_vhdl 3
    "Language: vhdl.*CDC     : 16 crossing path.*11 synchronizer structure.*CDC-006.*S0 async-fifo"
    analyze ${PROJECT_SOURCE_DIR}/examples/vhdl/cdc_advanced/cdc_advanced_vhdl.ocdc.json)
opencdc_cli_test(analyze_mixed 0
    "Language: verilog-2001 \\+ vhdl.*Instances: 8.*CDC     : 7 crossing path.*1 path\\(s\\) at potential risk, 5 path\\(s\\) need review"
    analyze ${PROJECT_SOURCE_DIR}/examples/mixed/smoke/smoke_mixed.ocdc.json)
opencdc_cli_test(analyze_primitives 3
    "Clocks  : 4.*top.u_mmcm.CLKOUT0  \\[divider\\].*period=5ns \\(200 MHz\\).*top.u_mmcm.CLKOUT1  \\[divider\\].*period=20ns.*FE-PRIMITIVES.*CDC     : 11 crossing path\\(s\\), 9 synchronized.*Rules   : 1 error violation"
    analyze ${PROJECT_SOURCE_DIR}/examples/primitives/primitives.ocdc.json)
opencdc_cli_test(suggest_sdc 3
    "Suggested SDC: .*suggested.sdc \\(0 clock\\(s\\), 0 clock group\\(s\\), 0 TODO period\\(s\\); covers 0 of 0 clock pair"
    analyze ${PROJECT_SOURCE_DIR}/examples/primitives/primitives.ocdc.json -q
    --suggest-sdc ${_opencdc_test_work}/suggested.sdc)
opencdc_cli_test(analyze_quartus_project 3
    "Language: systemverilog-2017 \\+ vhdl.*alias=pll\\|altera_pll_i\\|general\\[1\\].gpll~PLL_OUTPUT_COUNTER\\|divclk.*PRJ-QSF-SKIPPED.*table.mif.*Quartus project imported: 3 source\\(s\\).*CON-EXCLUSIVE-AS-ASYNC.*CDC     : 3 crossing path\\(s\\), 1 synchronized, 2 unsynchronized.*1 unsynchronized path\\(s\\) covered by a timing exception.*demo_top.cfg_mode"
    analyze ${PROJECT_SOURCE_DIR}/examples/quartus_project/demo.qpf)
opencdc_cli_test(analyze_vivado_project 0
    "Language: verilog-2001 \\+ vhdl.*Hierarchy:.*u_sync \\(demo_lib_sync\\).*PRJ-XPR-DISABLED.*PRJ-XPR-SKIPPED.*init.coe.*Vivado project imported: 2 source\\(s\\), 2 constraint file\\(s\\), top 'demo_top'.*CDC     : 2 crossing path\\(s\\), 1 synchronized, 1 unsynchronized"
    analyze ${PROJECT_SOURCE_DIR}/examples/vivado_project/demo.xpr)
opencdc_cli_test(clock_pairs 0
    "clk_a -> clk_b \\(asynchronous\\): 6 path\\(s\\), 6 synchronized, 5 need review"
    analyze ${PROJECT_SOURCE_DIR}/examples/smoke/smoke.ocdc.json -q)
add_test(NAME cli.waive
    COMMAND ${CMAKE_COMMAND}
        "-DEXE=$<TARGET_FILE:opencdc>"
        "-DEXAMPLE_DIR=${PROJECT_SOURCE_DIR}/examples/cdc_advanced"
        "-DWORK=${_opencdc_test_work}/waive_work"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunWaive.cmake")
add_test(NAME cli.import_vivado
    COMMAND ${CMAKE_COMMAND}
        "-DEXE=$<TARGET_FILE:opencdc>"
        "-DEXAMPLE_DIR=${PROJECT_SOURCE_DIR}/examples/vivado_project"
        "-DQEXAMPLE_DIR=${PROJECT_SOURCE_DIR}/examples/quartus_project"
        "-DWORK=${_opencdc_test_work}/import_work"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunImport.cmake")
set(_gowin_netlist_work "${_opencdc_test_work}/gowin netlist work")
add_test(NAME cli.gowin_netlist_import
    COMMAND ${CMAKE_COMMAND}
        "-DEXE=$<TARGET_FILE:opencdc>"
        "-DWORK=${_gowin_netlist_work}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunGowinNetlistImport.cmake")
set_tests_properties(cli.gowin_netlist_import PROPERTIES FIXTURES_SETUP gowin_netlist_project)
foreach(vendor IN ITEMS gowin vivado quartus diamond)
    add_test(NAME cli.${vendor}_missing_inputs
        COMMAND ${CMAKE_COMMAND}
            "-DEXE=$<TARGET_FILE:opencdc>"
            "-DWORK=${_opencdc_test_work}/${vendor} missing work"
            "-DVENDOR=${vendor}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunProjectMissingInputs.cmake")
endforeach()
add_test(NAME cli.waiver_audit
    COMMAND ${CMAKE_COMMAND}
        "-DEXE=$<TARGET_FILE:opencdc>"
        "-DEXAMPLE_DIR=${PROJECT_SOURCE_DIR}/examples/cdc_advanced"
        "-DWORK=${_opencdc_test_work}/waiver_audit_work"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunWaiverAudit.cmake")
add_test(NAME cli.waiver_tutorial
    COMMAND ${CMAKE_COMMAND}
        "-DEXE=$<TARGET_FILE:opencdc>"
        "-DDOC=${PROJECT_SOURCE_DIR}/docs/tutorial-waivers.md"
        "-DEXAMPLE_DIR=${PROJECT_SOURCE_DIR}/examples/cdc_advanced"
        "-DWORK=${_opencdc_test_work}/waiver_tutorial_work"
        "-DSETUP=${CMAKE_CURRENT_SOURCE_DIR}/cli/TutorialSetup.cmake"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunDocConsole.cmake")
add_test(NAME cli.readme
    COMMAND ${CMAKE_COMMAND}
        "-DEXE=$<TARGET_FILE:opencdc>"
        "-DDOC=${PROJECT_SOURCE_DIR}/README.md"
        "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DWORK=${_opencdc_test_work}/readme_work"
        "-DSETUP=${CMAKE_CURRENT_SOURCE_DIR}/cli/ReadmeSetup.cmake"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunDocConsole.cmake")
# the document runner itself: a right document passes, a wrong line or exit code fails
foreach(doc right wrong_line wrong_exit)
    add_test(NAME cli.doc_runner_${doc}
        COMMAND ${CMAKE_COMMAND} "-DEXE=$<TARGET_FILE:opencdc>" "-DDOC=${CMAKE_CURRENT_SOURCE_DIR}/cli/docs/${doc}.md"
            "-DWORK=${_opencdc_test_work}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunDocConsole.cmake")
endforeach()
set_tests_properties(cli.doc_runner_wrong_line cli.doc_runner_wrong_exit PROPERTIES WILL_FAIL TRUE)
opencdc_cli_test(vivado_clocks 3
    "Vivado clock report check .*1/1 report\\(s\\), 5 Vivado clock\\(s\\), 4 matched, 0 period mismatch\\(es\\), 0 unmatched"
    analyze ${PROJECT_SOURCE_DIR}/examples/primitives/primitives.ocdc.json
    --vivado-clocks ${PROJECT_SOURCE_DIR}/examples/primitives/vivado_clocks.rpt)

# ---- Installed tree (install rules, Qt deployment on Windows) ----
add_test(NAME build.dependency_patches
    COMMAND ${CMAKE_COMMAND}
        "-DLOADER=${PROJECT_SOURCE_DIR}/cmake/ApplyPatches.cmake"
        "-DGIT_EXECUTABLE=${GIT_EXECUTABLE}"
        "-DWORK=${_opencdc_test_work}/dependency_patch_work"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/package/DependencyPatches.cmake")

add_test(NAME package.install_smoke
    COMMAND ${CMAKE_COMMAND}
        "-DBUILD_DIR=${PROJECT_BINARY_DIR}"
        "-DCONFIG=$<CONFIG>"
        "-DPREFIX=${_opencdc_test_work}/install_smoke/$<CONFIG>"
        "-DDATA_DIR=${OPENCDC_DATA_DIR}"
        "-DVERSION=${PROJECT_VERSION}"
        "-DGUI=$<TARGET_EXISTS:opencdc-gui>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/package/InstallSmoke.cmake")
set_tests_properties(package.install_smoke PROPERTIES LABELS package)
if(APPLE)
    add_test(NAME package.macos_layout
        COMMAND ${CMAKE_COMMAND}
            "-DCONFIG_FILE=${PROJECT_BINARY_DIR}/CPackConfig.cmake"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/package/MacPackageLayout.cmake")
    set_tests_properties(package.macos_layout PROPERTIES LABELS package)
endif()
if(APPLE AND TARGET opencdc-gui)
    add_test(NAME package.macos_development_app
        COMMAND ${CMAKE_COMMAND}
            "-DDEPLOY=${PROJECT_SOURCE_DIR}/cmake/MacDevelopmentApp.cmake"
            "-DWORK=${_opencdc_test_work}/macos_development_app"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/package/MacDevelopmentAppSmoke.cmake")
    set_tests_properties(package.macos_development_app PROPERTIES LABELS package)
endif()

# ---- Benchmark regression (generated design, exact synchronizer census) ----
# tools/bench/gen_bench.py is deterministic; a 4-domain SoC with 128 blocks
# per domain has ~4.8k registers and every kind of link. Larger runs are
# documented in docs/benchmarks.md.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME cli.qualifier_capture_clock
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/cli/qualifier_capture_clock.py"
            "$<TARGET_FILE:opencdc>" "${_opencdc_test_work}/qualifier_capture_clock")
    set_tests_properties(cli.qualifier_capture_clock PROPERTIES FIXTURES_SETUP qualifier_clock_projects)
    add_test(NAME cli.retimed_qualifier
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/cli/retimed_qualifier.py"
            "$<TARGET_FILE:opencdc>" "${_opencdc_test_work}/retimed_qualifier")
    add_test(NAME cli.review_reasons
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/cli/review_reasons.py"
            "$<TARGET_FILE:opencdc>" "${_opencdc_test_work}/review_reasons"
            "${_opencdc_test_work}/data_recognition_depth" "${_opencdc_test_work}/reset_recognition_depth")
    set_tests_properties(cli.review_reasons PROPERTIES FIXTURES_REQUIRED "data_depth_projects;reset_depth_projects")
    add_test(NAME cli.data_recognition_depth
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/cli/data_recognition_depth.py"
            "$<TARGET_FILE:opencdc>" "${_opencdc_test_work}/data_recognition_depth")
    set_tests_properties(cli.data_recognition_depth PROPERTIES FIXTURES_SETUP data_depth_projects)
    add_test(NAME cli.reset_recognition_depth
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/cli/reset_recognition_depth.py"
            "$<TARGET_FILE:opencdc>" "${_opencdc_test_work}/reset_recognition_depth")
    set_tests_properties(cli.reset_recognition_depth PROPERTIES FIXTURES_SETUP reset_depth_projects)
    add_test(NAME cli.reset_equivalent_controls
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/cli/reset_equivalent_controls.py"
            "$<TARGET_FILE:opencdc>" "${_opencdc_test_work}/reset_equivalent_controls")
    set_tests_properties(cli.reset_equivalent_controls PROPERTIES FIXTURES_SETUP reset_equivalent_projects)
    add_test(NAME cli.reset_stage_controls
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/cli/reset_stage_controls.py"
            "$<TARGET_FILE:opencdc>" "${_opencdc_test_work}/reset_stage_controls")
    add_test(NAME cli.reset_scale_generator
        COMMAND ${CMAKE_COMMAND} "-DEXE=$<TARGET_FILE:opencdc>" "-DPY=${Python3_EXECUTABLE}"
            "-DGEN=${PROJECT_SOURCE_DIR}/tools/bench/gen_bench.py" "-DWORK=${_opencdc_test_work}/reset_scale"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunResetScale.cmake")
endif()

if(Python3_Interpreter_FOUND)
    set(_bench_dir "${_opencdc_test_work}/bench/soc_4x128")
    add_test(NAME bench.generate_soc
        COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/bench/gen_bench.py"
            soc --domains 4 --blocks 128 --out "${_bench_dir}")
    set_tests_properties(bench.generate_soc PROPERTIES FIXTURES_SETUP bench_soc LABELS bench)
    opencdc_cli_test(bench_soc 3
        "4788 registers.*784 crossing path.*748 synchronizer structure\\(s\\) \\(async-fifo x18, qualified-data x360, reset-sync x4, single-flop x6, toggle x360\\); 778 synchronized and 6 unsynchronized.*hits: CDC-003 x6"
        analyze "${_bench_dir}/bench.ocdc.json" -q)
    set_tests_properties(cli.bench_soc PROPERTIES FIXTURES_REQUIRED bench_soc LABELS bench)
endif()

# ---- GUI smoke test (headless, offscreen platform) ----
if(TARGET opencdc-gui)
    add_test(NAME gui.smoke
        COMMAND opencdc-gui --smoke-test ${_smoke_project})
    set_tests_properties(gui.smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME gui.instance_cdc_filter
        COMMAND opencdc-gui --smoke-test "${CMAKE_CURRENT_SOURCE_DIR}/reference/instance-filter/project.ocdc.json")
    set_tests_properties(gui.instance_cdc_filter PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(APPLE)
        add_test(NAME gui.path_hierarchy COMMAND opencdc-gui --path-hierarchy-test
            "${CMAKE_CURRENT_SOURCE_DIR}/reference/instance-filter/project.ocdc.json")
        set_tests_properties(gui.path_hierarchy PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.hierarchy_lookup COMMAND opencdc-gui --hierarchy-lookup-test
            "${CMAKE_CURRENT_SOURCE_DIR}/reference/instance-filter/project.ocdc.json")
        set_tests_properties(gui.hierarchy_lookup PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.path_filter_return COMMAND opencdc-gui --path-filter-return-test
            "${PROJECT_SOURCE_DIR}/examples/cdc_advanced/cdc_advanced.ocdc.json")
        set_tests_properties(gui.path_filter_return PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.review_filters COMMAND opencdc-gui --review-filter-test
            "${CMAKE_CURRENT_SOURCE_DIR}/reference/instance-filter/project.ocdc.json")
        set_tests_properties(gui.review_filters PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.rule_report_review COMMAND opencdc-gui --rule-report-review-test
            "${PROJECT_SOURCE_DIR}/examples/cdc_advanced/cdc_advanced_waived.ocdc.json")
        set_tests_properties(gui.rule_report_review PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.output_blocker_review COMMAND opencdc-gui --output-blocker-review-test
            "${PROJECT_SOURCE_DIR}/examples/output_ports/output_ports.ocdc.json")
        set_tests_properties(gui.output_blocker_review PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.path_review_rerun COMMAND opencdc-gui --path-review-rerun-test)
        set_tests_properties(gui.path_review_rerun PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
    set_tests_properties(cli.strict_cdc_check PROPERTIES FIXTURES_SETUP strict_cdc_projects)
    if(APPLE)
        if(Python3_Interpreter_FOUND)
            add_test(NAME gui.review_context COMMAND opencdc-gui --review-context-test "${_bench_dir}/bench.ocdc.json")
            set_tests_properties(gui.review_context PROPERTIES FIXTURES_REQUIRED bench_soc
                ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
            add_test(NAME gui.result_scale COMMAND opencdc-gui --result-scale-test "${_bench_dir}/bench.ocdc.json")
            set_tests_properties(gui.result_scale PROPERTIES FIXTURES_REQUIRED bench_soc
                ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
        endif()
        if(Python3_Interpreter_FOUND)
            add_test(NAME gui.qualifier_capture_clock COMMAND opencdc-gui --qualifier-clock-view-test
                "${_opencdc_test_work}/qualifier_capture_clock")
            set_tests_properties(gui.qualifier_capture_clock PROPERTIES FIXTURES_REQUIRED qualifier_clock_projects
                ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
            add_test(NAME gui.deep_data_schematic COMMAND opencdc-gui --deep-data-schematic-test
                "${_opencdc_test_work}/data_recognition_depth")
            set_tests_properties(gui.deep_data_schematic PROPERTIES FIXTURES_REQUIRED data_depth_projects
                ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
            add_test(NAME gui.deep_reset_schematic COMMAND opencdc-gui --deep-reset-schematic-test
                "${_opencdc_test_work}/reset_recognition_depth")
            set_tests_properties(gui.deep_reset_schematic PROPERTIES FIXTURES_REQUIRED reset_depth_projects
                ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
            add_test(NAME gui.equivalent_control_schematic COMMAND opencdc-gui --equivalent-control-schematic-test
                "${_opencdc_test_work}/reset_equivalent_controls")
            set_tests_properties(gui.equivalent_control_schematic PROPERTIES FIXTURES_REQUIRED reset_equivalent_projects
                ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
        endif()
        add_test(NAME gui.reset_reader_schematic COMMAND opencdc-gui --reset-reader-schematic-test
            "${_opencdc_test_work}/reset_internal_readers")
        set_tests_properties(gui.reset_reader_schematic PROPERTIES FIXTURES_REQUIRED reset_internal_reader_projects
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
        foreach(case IN ITEMS scalar_2_2 scalar_2_1 foreign_2_2 packed_2_2)
            add_test(NAME gui.reset_internal_${case} COMMAND opencdc-gui --acceptance-test
                "${_opencdc_test_work}/reset_internal_readers/${case}.ocdc.json")
            set_tests_properties(gui.reset_internal_${case} PROPERTIES FIXTURES_REQUIRED reset_internal_reader_projects
                ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
        endforeach()
        add_test(NAME gui.multistage_output COMMAND opencdc-gui --multistage-output-test
            "${_opencdc_test_work}/multistage_output")
        set_tests_properties(gui.multistage_output PROPERTIES FIXTURES_REQUIRED multistage_output_projects
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
        add_test(NAME gui.output_observation COMMAND opencdc-gui --output-observation-test
            "${_opencdc_test_work}/lowered_output_depth")
        set_tests_properties(gui.output_observation PROPERTIES FIXTURES_REQUIRED lowered_output_projects
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
        add_test(NAME gui.flat_output_smoke COMMAND opencdc-gui --smoke-test
            "${_opencdc_test_work}/lowered_output_depth/clean.ocdc.json")
        set_tests_properties(gui.flat_output_smoke PROPERTIES FIXTURES_REQUIRED lowered_output_projects
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
        add_test(NAME gui.lowered_output_depth COMMAND opencdc-gui --acceptance-test
            "${_opencdc_test_work}/lowered_output_depth/tap.ocdc.json")
        set_tests_properties(gui.lowered_output_depth PROPERTIES FIXTURES_REQUIRED lowered_output_projects
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
        add_test(NAME gui.single_stage_review COMMAND opencdc-gui --single-stage-review-test
            "${_opencdc_test_work}/single_stage_acceptance/review_mix.ocdc.json")
        set_tests_properties(gui.single_stage_review PROPERTIES FIXTURES_REQUIRED single_stage_projects
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
        add_test(NAME gui.strict_cdc_single_stage COMMAND opencdc-gui --acceptance-test
            "${_opencdc_test_work}/single_stage_acceptance/single.ocdc.json")
        set_tests_properties(gui.strict_cdc_single_stage PROPERTIES FIXTURES_REQUIRED single_stage_projects
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
        add_test(NAME gui.skipped_search_scale COMMAND opencdc-gui --skipped-search-benchmark 20000)
        set_tests_properties(gui.skipped_search_scale PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
        add_test(NAME gui.output_coverage COMMAND opencdc-gui --output-coverage-test
            "${_opencdc_test_work}/strict_cdc_check")
        set_tests_properties(gui.output_coverage PROPERTIES
            FIXTURES_REQUIRED strict_cdc_projects ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.exception_coverage COMMAND opencdc-gui --exception-coverage-test
            "${_opencdc_test_work}/strict_cdc_check")
        set_tests_properties(gui.exception_coverage PROPERTIES
            FIXTURES_REQUIRED strict_cdc_projects ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.read_only_review COMMAND opencdc-gui --read-only-review-test
            "${_opencdc_test_work}/strict_cdc_check")
        set_tests_properties(gui.read_only_review PROPERTIES
            FIXTURES_REQUIRED strict_cdc_projects ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.clock_pair_review COMMAND opencdc-gui --clock-pair-review-test
            "${_opencdc_test_work}/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json")
        set_tests_properties(gui.clock_pair_review PROPERTIES
            FIXTURES_REQUIRED strict_cdc_projects ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.clock_relation_sources COMMAND opencdc-gui --clock-relation-source-test
            "${_opencdc_test_work}/strict_cdc_check/directional_forward.ocdc.json")
        set_tests_properties(gui.clock_relation_sources PROPERTIES
            FIXTURES_REQUIRED strict_cdc_projects ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.clock_pair_pages COMMAND opencdc-gui --clock-pair-pages-test 18)
        set_tests_properties(gui.clock_pair_pages PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.loop_cut_pages COMMAND opencdc-gui --loop-cut-pages-test)
        set_tests_properties(gui.loop_cut_pages PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.unsupported_rtl_pages COMMAND opencdc-gui --unsupported-rtl-pages-test 203)
        set_tests_properties(gui.unsupported_rtl_pages PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.synchronizer_pages COMMAND opencdc-gui --synchronizer-pages-test
            "${PROJECT_SOURCE_DIR}/examples/cdc_advanced/cdc_advanced.ocdc.json")
        set_tests_properties(gui.synchronizer_pages PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.structure_path_preview COMMAND opencdc-gui --structure-path-preview-test
            "${CMAKE_CURRENT_SOURCE_DIR}/reference/structure-paths/project.ocdc.json")
        set_tests_properties(gui.structure_path_preview PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.schematic_budget COMMAND opencdc-gui --schematic-budget-test
            "${CMAKE_CURRENT_SOURCE_DIR}/reference/structure-paths/project.ocdc.json")
        set_tests_properties(gui.schematic_budget PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.schematic_index COMMAND opencdc-gui --schematic-index-test
            "${PROJECT_SOURCE_DIR}/examples/cdc_advanced/cdc_advanced.ocdc.json")
        set_tests_properties(gui.schematic_index PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        foreach(case IN ITEMS compound_waiver_shared endpoint_evidence_split_mixed combined_exception_split)
            add_test(NAME gui.path_evidence_${case} COMMAND opencdc-gui --path-evidence-test
                "${_opencdc_test_work}/strict_cdc_check/${case}.ocdc.json")
            set_tests_properties(gui.path_evidence_${case} PROPERTIES
                FIXTURES_REQUIRED strict_cdc_projects ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        endforeach()
    endif()
    foreach(case IN ITEMS clean quiet_option unmodeled_clock_constraints_strict broken auto_top quartus_fitter_clock quartus_fitter_data
                          qualified crossing exception_register_partial delay_reference_async timed_output_unclocked
                          output_checks_quartus_fallback delay_no_ref_quiet_input output_clock_setup directional_forward
                          output-reconvergence/output_rejoin generated_family_ambiguous generated_master_ambiguous
                          generated_waveform_order generated_duty_inverted generated_duty_zero primary_waveform_typo
                          quartus_source_inverted quartus_source_ambiguous quartus_clock_phase_shift quartus_clock_phase_zero_divisor
                          generated_source_dynamic tcl_deferred_condition tcl_deferred_list tcl_selector_group
                          tcl_constraint_review_pending
                          deferred_max_delay_missing_clock deferred_max_delay_resolved_register
                          quartus_clock_info_delay quartus_clock_info_multiple
                          quartus_clock_collection_iterate quartus_clock_collection_deferred
                          quartus_pin_variable quartus_pin_bit_members quartus_pin_alias_typo quartus_pin_real_path quartus_pin_search
                          regexp_clock_capture regexp_invalid_pattern
                          unresolved_clock_coverage unsupported_rtl_coverage skipped_clock_connections latch_inputs_mixed
                          clock_control_loop clock_control_undriven clock_control_driven
                          clock_fixed_gates
                          inactive_clock_coverage
                          clock_logical_gates clock_logical_open
                          clock_mux_aliased_arms clock_mux_unknown_arms
                          partial_clock_branches
                          clock_nested_fixed clock_nested_unresolved
                          divider_ambiguous_master divider_fixed_master
                          stopped_register_clocks
                          inactive_reset_coverage
                          fixed_sync_controls live_sync_controls
                          asserted_sync_reset variable_sync_reset
                          fixed_data_mux variable_data_mux fixed_data_gates vector_boolean_fixed
                          reduction_clock_forwarded gated_reduction_clean dynamic_clock_polarity
                          composite_clock_polarity
                          comb_loop_output comb_loop_acyclic alias_loop undriven_dependencies
                          mixed_input_default mixed_input_wildcard mixed_output_conflict mixed_output_disjoint
                          mixed_output_constant mixed_output_concat mixed_port_duplicate
                          mixed_reverse_overlap mixed_reverse_disjoint native_port_overlap native_port_disjoint
                          native_input_gap native_input_slice_default)
        if(case MATCHES "^regexp_" AND NOT APPLE)
            continue()
        endif()
        if(case STREQUAL "clean" OR case STREQUAL "mixed_input_default" OR case STREQUAL "mixed_input_wildcard"
           OR case STREQUAL "mixed_output_disjoint" OR case STREQUAL "mixed_output_concat"
           OR case STREQUAL "mixed_reverse_disjoint" OR case STREQUAL "native_port_disjoint"
           OR case STREQUAL "native_input_slice_default" OR case STREQUAL "generated_duty_inverted"
           OR case STREQUAL "quartus_source_inverted" OR case STREQUAL "quartus_clock_phase_shift"
           OR case STREQUAL "quartus_clock_info_delay" OR case STREQUAL "quartus_clock_collection_iterate"
           OR case STREQUAL "regexp_clock_capture" OR case STREQUAL "quartus_pin_variable"
           OR case STREQUAL "quartus_pin_bit_members" OR case STREQUAL "quartus_pin_real_path"
           OR case STREQUAL "quartus_pin_search"
           OR case STREQUAL "divider_fixed_master" OR case STREQUAL "reduction_clock_forwarded"
           OR case STREQUAL "deferred_max_delay_resolved_register")
            set(expected "Strict CDC passed")
        elseif(case STREQUAL "generated_family_ambiguous" OR case STREQUAL "generated_master_ambiguous"
               OR case STREQUAL "mixed_output_conflict" OR case STREQUAL "generated_waveform_order"
               OR case STREQUAL "generated_duty_zero" OR case STREQUAL "primary_waveform_typo"
               OR case STREQUAL "quartus_clock_phase_zero_divisor" OR case STREQUAL "quartus_clock_info_multiple"
               OR case STREQUAL "regexp_invalid_pattern"
               OR case STREQUAL "mixed_output_constant"
               OR case STREQUAL "mixed_port_duplicate" OR case STREQUAL "mixed_reverse_overlap"
               OR case STREQUAL "native_port_overlap" OR case STREQUAL "native_input_gap")
            set(expected "Strict CDC blocked.*analysis-errors=1")
        elseif(case STREQUAL "quiet_option")
            set(expected "Strict CDC blocked.*ignored-constraint-options=1")
        elseif(case STREQUAL "unmodeled_clock_constraints_strict")
            set(expected "Strict CDC blocked unmodeled-clock-constraints=3")
        elseif(case STREQUAL "tcl_constraint_review_pending")
            set(expected "Strict CDC blocked.*analysis-warnings=2.*unresolved-tcl-constraints=1.*unknown-clock-crossings=1")
        elseif(case STREQUAL "quartus_clock_collection_deferred" OR case STREQUAL "dynamic_clock_polarity")
            set(expected "Strict CDC blocked.*analysis-warnings=1")
        elseif(case STREQUAL "quartus_source_ambiguous")
            set(expected "Strict CDC blocked.*analysis-warnings=2.*unknown-clock-crossings=1")
        elseif(case STREQUAL "composite_clock_polarity")
            set(expected "Strict CDC blocked.*analysis-warnings=7")
        elseif(case STREQUAL "generated_source_dynamic")
            set(expected "Strict CDC blocked.*analysis-warnings=5.*unknown-clock-crossings=3")
        elseif(case STREQUAL "tcl_deferred_condition" OR case STREQUAL "tcl_deferred_list"
               OR case STREQUAL "tcl_selector_group" OR case STREQUAL "deferred_max_delay_missing_clock")
            set(expected "Strict CDC blocked.*analysis-warnings=1.*unknown-clock-crossings=1")
        elseif(case STREQUAL "auto_top")
            set(expected "Strict CDC blocked unconfirmed-top-selection=1")
        elseif(case STREQUAL "quartus_fitter_clock")
            set(expected "Strict CDC blocked unmatched-constraints=2")
        elseif(case STREQUAL "quartus_pin_alias_typo")
            set(expected "Strict CDC blocked.*unmatched-constraints=")
        elseif(case STREQUAL "quartus_fitter_data")
            set(expected "Strict CDC blocked analysis-warnings=1 unmatched-constraints=3 excluded-sources=1")
        elseif(case STREQUAL "qualified")
            set(expected "Strict CDC blocked unverified-protocol-paths=1")
        elseif(case STREQUAL "crossing")
            set(expected "Strict CDC blocked.*violating-paths=1")
        elseif(case STREQUAL "exception_register_partial")
            set(expected "Strict CDC blocked.*unknown-clock-crossings=1.*paths-need-review=1")
        elseif(case STREQUAL "delay_reference_async" OR case STREQUAL "output_clock_setup"
               OR case STREQUAL "directional_forward")
            set(expected "Strict CDC blocked.*output-crossings=1")
        elseif(case STREQUAL "timed_output_unclocked" OR case STREQUAL "output_checks_quartus_fallback")
            set(expected "Strict CDC blocked unverified-output-connections=1")
        elseif(case STREQUAL "delay_no_ref_quiet_input")
            set(expected "Strict CDC blocked unreferenced-port-delays=1")
        elseif(case STREQUAL "output-reconvergence/output_rejoin")
            set(expected "Strict CDC blocked paths-at-risk=2")
        elseif(case STREQUAL "unresolved_clock_coverage")
            set(expected "Strict CDC blocked.*unresolved-registers=501")
        elseif(case STREQUAL "unsupported_rtl_coverage")
            set(expected "Strict CDC blocked.*unsupported-rtl=1")
        elseif(case STREQUAL "skipped_clock_connections")
            set(expected "Strict CDC blocked.*excluded-sources=1.*excluded-destinations=2")
        elseif(case STREQUAL "latch_inputs_mixed")
            set(expected "Strict CDC blocked excluded-sources=1 excluded-destinations=2")
        elseif(case STREQUAL "comb_loop_output" OR case STREQUAL "alias_loop" OR case STREQUAL "clock_control_loop")
            set(expected "Strict CDC blocked.*combinational-loops=1")
        elseif(case STREQUAL "comb_loop_acyclic")
            set(expected "Strict CDC passed")
        elseif(case STREQUAL "undriven_dependencies")
            set(expected "Strict CDC blocked analysis-warnings=2 undriven-dependencies=2")
        elseif(case STREQUAL "clock_logical_open")
            set(expected "Strict CDC blocked analysis-warnings=1 undriven-dependencies=1")
        elseif(case STREQUAL "clock_control_undriven")
            set(expected "Strict CDC blocked analysis-warnings=2 undriven-dependencies=1 unknown-clock-crossings=1")
        elseif(case STREQUAL "clock_control_driven")
            set(expected "Strict CDC blocked.*unknown-clock-crossings=1")
        elseif(case STREQUAL "clock_logical_gates" OR case STREQUAL "clock_mux_aliased_arms")
            set(expected "Strict CDC blocked.*unknown-clock-crossings=2")
        elseif(case STREQUAL "gated_reduction_clean")
            set(expected "Strict CDC blocked.*unknown-clock-crossings=6")
        elseif(case STREQUAL "clock_fixed_gates")
            set(expected "Strict CDC blocked analysis-warnings=2")
        elseif(case STREQUAL "clock_mux_unknown_arms")
            set(expected "Strict CDC blocked.*unresolved-registers=2")
        elseif(case STREQUAL "partial_clock_branches")
            set(expected "Strict CDC blocked.*unresolved-registers=3")
        elseif(case STREQUAL "clock_nested_fixed")
            set(expected "Strict CDC blocked analysis-warnings=4")
        elseif(case STREQUAL "clock_nested_unresolved")
            set(expected "Strict CDC blocked.*unresolved-registers=1")
        elseif(case STREQUAL "divider_ambiguous_master")
            set(expected "Strict CDC blocked.*unknown-clock-crossings=1")
        elseif(case STREQUAL "stopped_register_clocks")
            set(expected "Strict CDC blocked.*unresolved-registers=2")
        elseif(case STREQUAL "inactive_reset_coverage")
            set(expected "Strict CDC blocked analysis-warnings=1 paths-at-risk=1")
        elseif(case STREQUAL "fixed_sync_controls")
            set(expected "Strict CDC blocked analysis-warnings=1 violating-paths=2")
        elseif(case STREQUAL "live_sync_controls")
            set(expected "Strict CDC blocked.*undriven-dependencies=4.*violating-paths=3")
        elseif(case STREQUAL "asserted_sync_reset")
            set(expected "Strict CDC blocked analysis-warnings=1 violating-paths=2")
        elseif(case STREQUAL "variable_sync_reset")
            set(expected "Strict CDC blocked.*undriven-dependencies=5.*violating-paths=2")
        elseif(case STREQUAL "fixed_data_mux")
            set(expected "Strict CDC blocked.*undriven-dependencies=1.*violating-paths=2")
        elseif(case STREQUAL "variable_data_mux")
            set(expected "Strict CDC blocked.*undriven-dependencies=3.*violating-paths=4")
        elseif(case STREQUAL "fixed_data_gates")
            set(expected "Strict CDC blocked.*undriven-dependencies=1.*violating-paths=1")
        elseif(case STREQUAL "vector_boolean_fixed")
            set(expected "Strict CDC blocked.*violating-paths=3")
        elseif(case STREQUAL "inactive_clock_coverage")
            set(expected "Strict CDC blocked.*excluded-sources=1.*excluded-destinations=1.*unverified-output-connections=1")
        else()
            set(expected "Strict CDC blocked.*analysis-errors=[1-9][0-9]*.*cdc-unavailable=1")
        endif()
        string(REPLACE "/" "_" test_case "${case}")
        add_test(NAME gui.strict_cdc_${test_case}
            COMMAND ${CMAKE_COMMAND} "-DEXE=$<TARGET_FILE:opencdc-gui>"
                "-DARGS=--acceptance-test;${_opencdc_test_work}/strict_cdc_check/${case}.ocdc.json"
                "-DEXPECTED_RC=0" "-DEXPECTED_REGEX=${expected}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunCli.cmake")
        set_tests_properties(gui.strict_cdc_${test_case} PROPERTIES
            FIXTURES_REQUIRED strict_cdc_projects ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        if(WIN32)
            set_tests_properties(gui.strict_cdc_${test_case} PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
        endif()
    endforeach()
    add_test(NAME gui.cancellation COMMAND opencdc-gui --cancel-test ${_smoke_project})
    set_tests_properties(gui.cancellation PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(APPLE)
        add_test(NAME gui.manifest_refresh COMMAND opencdc-gui --manifest-refresh-test ${_smoke_project})
        set_tests_properties(gui.manifest_refresh PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.clock_matrix COMMAND opencdc-gui --clock-matrix-test 48)
        set_tests_properties(gui.clock_matrix PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.clock_topology COMMAND opencdc-gui --clock-topology-test)
        set_tests_properties(gui.clock_topology PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.max_delay_limits COMMAND opencdc-gui --max-delay-limits-test 257)
        set_tests_properties(gui.max_delay_limits PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.clock_register_review COMMAND opencdc-gui --clock-register-review-test 2)
        set_tests_properties(gui.clock_register_review PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.message_model COMMAND opencdc-gui --message-model-test)
        set_tests_properties(gui.message_model PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.message_search COMMAND opencdc-gui --message-search-test
            "${_opencdc_test_work}/strict_cdc_check/exception_edge_missing.ocdc.json")
        set_tests_properties(gui.message_search PROPERTIES
            FIXTURES_REQUIRED strict_cdc_projects ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.output_table COMMAND opencdc-gui --output-table-test 64)
        set_tests_properties(gui.output_table PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.waiver_table COMMAND opencdc-gui --waiver-table-test 64)
        set_tests_properties(gui.waiver_table PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.waiver_review_rerun COMMAND opencdc-gui --waiver-review-rerun-test
            "${PROJECT_SOURCE_DIR}/examples/cdc_advanced/cdc_advanced.ocdc.json")
        set_tests_properties(gui.waiver_review_rerun PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.file_list_refresh COMMAND opencdc-gui --file-list-refresh-test)
        set_tests_properties(gui.file_list_refresh PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.vendor_refresh COMMAND opencdc-gui --vendor-refresh-test)
        set_tests_properties(gui.vendor_refresh PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.project_folder_open COMMAND opencdc-gui --project-folder-open-test ${_smoke_project})
        set_tests_properties(gui.project_folder_open PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        add_test(NAME gui.protocol_review COMMAND opencdc-gui --protocol-review-test ${_smoke_project})
        set_tests_properties(gui.protocol_review PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        add_test(NAME gui.project_read_retry COMMAND opencdc-gui --project-read-retry-test ${_smoke_project})
        set_tests_properties(gui.project_read_retry PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        add_test(NAME gui.project_read_retired_capacity COMMAND opencdc-gui --project-read-retired-capacity-test ${_smoke_project})
        set_tests_properties(gui.project_read_retired_capacity PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
        add_test(NAME gui.project_read_capacity COMMAND opencdc-gui --project-read-capacity-test ${_smoke_project})
        set_tests_properties(gui.project_read_capacity PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
        add_test(NAME gui.project_folder_recovery_pending COMMAND opencdc-gui --project-folder-recovery-pending-test ${_smoke_project})
        set_tests_properties(gui.project_folder_recovery_pending PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 75)
        add_test(NAME gui.project_folder_recovery COMMAND opencdc-gui --project-folder-recovery-test ${_smoke_project})
        set_tests_properties(gui.project_folder_recovery PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
        add_test(NAME gui.blocked_project_read COMMAND opencdc-gui --blocked-project-read-test ${_smoke_project})
        set_tests_properties(gui.blocked_project_read PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        add_test(NAME gui.background_reload COMMAND opencdc-gui --background-reload-test ${_smoke_project})
        set_tests_properties(gui.background_reload PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.background_export COMMAND opencdc-gui --background-export-test ${_smoke_project})
        set_tests_properties(gui.background_export PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.schematic_png_bounds COMMAND opencdc-gui --schematic-png-bounds-test ${_smoke_project})
        set_tests_properties(gui.schematic_png_bounds PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.background_schematic_export COMMAND opencdc-gui --background-schematic-export-test ${_smoke_project})
        set_tests_properties(gui.background_schematic_export PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.background_clock_svg_export
            COMMAND opencdc-gui --background-clock-svg-export-test ${_smoke_project})
        set_tests_properties(gui.background_clock_svg_export PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.close_analysis COMMAND opencdc-gui --close-analysis-test ${_smoke_project})
        set_tests_properties(gui.close_analysis PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.source_links COMMAND ${CMAKE_COMMAND} "-DEXE=$<TARGET_FILE:opencdc-gui>"
            "-DWORK=${_opencdc_test_work}/source-links" "-DEXAMPLE_DIR=${PROJECT_SOURCE_DIR}/examples/smoke"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunSourceLinks.cmake")
        set_tests_properties(gui.source_links PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.source_search COMMAND opencdc-gui --source-search-test)
        set_tests_properties(gui.source_search PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.source_history COMMAND opencdc-gui --source-history-test "${_smoke_project}")
        set_tests_properties(gui.source_history PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.project_drop COMMAND opencdc-gui --project-drop-test "${_smoke_project}"
            "${PROJECT_SOURCE_DIR}/examples/vivado_project/demo.xpr")
        set_tests_properties(gui.project_drop PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.project_file_open COMMAND opencdc-gui --project-file-open-test "${_smoke_project}")
        set_tests_properties(gui.project_file_open PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.project_file_list_open COMMAND ${CMAKE_COMMAND} "-DEXE=$<TARGET_FILE:opencdc-gui>"
            "-DWORK=${_opencdc_test_work}/project-file-list-open" "-DEXAMPLE_DIR=${PROJECT_SOURCE_DIR}/examples/smoke"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunProjectFileListOpen.cmake")
        set_tests_properties(gui.project_file_list_open PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 65)
        add_test(NAME gui.project_save_dialog COMMAND opencdc-gui --project-save-dialog-test "${_smoke_project}"
            "${PROJECT_SOURCE_DIR}/examples/vivado_project/demo.xpr")
        set_tests_properties(gui.project_save_dialog PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 20)
        add_test(NAME gui.window_layout COMMAND ${CMAKE_COMMAND} "-DEXE=$<TARGET_FILE:opencdc-gui>"
            "-DWORK=${_opencdc_test_work}/window-layout" -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunWindowLayout.cmake")
        set_tests_properties(gui.window_layout PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        add_test(NAME gui.recent_projects COMMAND ${CMAKE_COMMAND} "-DEXE=$<TARGET_FILE:opencdc-gui>"
            "-DWORK=${_opencdc_test_work}/recent-projects" "-DGOWIN=${_gowin_netlist_work}/board.gprj"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunRecentProjects.cmake")
        set_tests_properties(gui.recent_projects PROPERTIES
            FIXTURES_REQUIRED gowin_netlist_project ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
    add_test(NAME gui.cdc_rules
        COMMAND opencdc-gui --smoke-test ${PROJECT_SOURCE_DIR}/examples/cdc_rules/cdc_rules.ocdc.json)
    set_tests_properties(gui.cdc_rules PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME gui.cdc_advanced
        COMMAND opencdc-gui --smoke-test ${PROJECT_SOURCE_DIR}/examples/cdc_advanced/cdc_advanced.ocdc.json)
    set_tests_properties(gui.cdc_advanced PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME gui.cdc_advanced_waived
        COMMAND opencdc-gui --smoke-test ${PROJECT_SOURCE_DIR}/examples/cdc_advanced/cdc_advanced_waived.ocdc.json)
    set_tests_properties(gui.cdc_advanced_waived PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME gui.vhdl_mixed
        COMMAND opencdc-gui --smoke-test ${PROJECT_SOURCE_DIR}/examples/mixed/cdc_advanced/cdc_advanced_mixed.ocdc.json)
    set_tests_properties(gui.vhdl_mixed PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME gui.quartus_project
        COMMAND opencdc-gui --smoke-test ${PROJECT_SOURCE_DIR}/examples/quartus_project/demo.qpf)
    set_tests_properties(gui.quartus_project PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME gui.vivado_project
        COMMAND opencdc-gui --smoke-test ${PROJECT_SOURCE_DIR}/examples/vivado_project/demo.xpr)
    set_tests_properties(gui.vivado_project PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME gui.gowin_netlist_import
        COMMAND opencdc-gui --smoke-test "${_gowin_netlist_work}/board.gprj"
            --gowin-netlist "Gowin Source/a.vo" --gowin-netlist "Gowin Source/b.vo")
    set_tests_properties(gui.gowin_netlist_import PROPERTIES
        FIXTURES_REQUIRED gowin_netlist_project ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME gui.primitives
        COMMAND opencdc-gui --smoke-test ${PROJECT_SOURCE_DIR}/examples/primitives/primitives.ocdc.json)
    set_tests_properties(gui.primitives PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME gui.output_ports
        COMMAND opencdc-gui --smoke-test ${PROJECT_SOURCE_DIR}/examples/output_ports/output_ports.ocdc.json)
    set_tests_properties(gui.output_ports PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME gui.waive_hit
        COMMAND opencdc-gui --waive-test ${PROJECT_SOURCE_DIR}/examples/cdc_advanced/cdc_advanced_waived.ocdc.json)
    set_tests_properties(gui.waive_hit PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME gui.waive_output
        COMMAND opencdc-gui --waive-test ${PROJECT_SOURCE_DIR}/examples/output_ports/output_ports.ocdc.json)
    set_tests_properties(gui.waive_output PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME gui.waive_timing_exception
        COMMAND opencdc-gui --waive-test ${PROJECT_SOURCE_DIR}/examples/quartus_project/demo.qpf)
    set_tests_properties(gui.waive_timing_exception PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        PASS_REGULAR_EXPRESSION "timing exception CDC-[0-9]+ W-[0-9]+")
    add_test(NAME gui.project_edit
        COMMAND opencdc-gui --edit-test ${PROJECT_SOURCE_DIR}/examples/mixed/cdc_advanced/cdc_advanced_mixed.ocdc.json)
    set_tests_properties(gui.project_edit PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME gui.project_edit_quartus
        COMMAND opencdc-gui --edit-test ${PROJECT_SOURCE_DIR}/examples/quartus_project/demo.qpf)
    set_tests_properties(gui.project_edit_quartus PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME gui.project_edit_gowin
        COMMAND opencdc-gui --edit-test "${_gowin_netlist_work}/auto_top.gprj"
            --gowin-netlist "Gowin Source/a.vo" --gowin-netlist "Gowin Source/b.vo")
    set_tests_properties(gui.project_edit_gowin PROPERTIES
        FIXTURES_REQUIRED gowin_netlist_project ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(APPLE)
        # The installed-tree smoke test also launches OpenCDC. Share one slot
        # with the desktop tests while allowing the headless tests to run in parallel.
        get_property(_desktop_tests DIRECTORY PROPERTY TESTS)
        list(FILTER _desktop_tests INCLUDE REGEX "^gui\\.")
        set_property(TEST ${_desktop_tests} package.install_smoke APPEND PROPERTY RESOURCE_LOCK opencdc_desktop)
    endif()
    if(WIN32)
        # Let the test find the Qt DLLs (and, through them, the platform plugins)
        # without running windeployqt first.
        set_tests_properties(gui.smoke gui.instance_cdc_filter gui.cdc_rules gui.cdc_advanced gui.cdc_advanced_waived gui.vhdl_mixed gui.project_edit gui.project_edit_gowin gui.project_edit_quartus gui.primitives gui.output_ports gui.waive_hit gui.waive_output gui.gowin_netlist_import PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    endif()
endif()

# Development tool: batch-parse VHDL files (used for the corpus check).
add_executable(opencdc-vhdl-parse ${PROJECT_SOURCE_DIR}/tools/vhdl/vhdl_parse.cpp)
target_link_libraries(opencdc-vhdl-parse PRIVATE opencdc_vhdl)
opencdc_set_warnings(opencdc-vhdl-parse)
add_executable(opencdc-vhdl-elab ${PROJECT_SOURCE_DIR}/tools/vhdl/vhdl_elab.cpp)
target_link_libraries(opencdc-vhdl-elab PRIVATE opencdc_frontend)
opencdc_set_warnings(opencdc-vhdl-elab)
