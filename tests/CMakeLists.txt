include(Catch)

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

target_link_libraries(opencdc_tests PRIVATE
    opencdc_vhdl
    opencdc_engine
    opencdc_ir
    opencdc_clock
    opencdc_rules
    opencdc_schematic
    nlohmann_json::nlohmann_json
    Catch2::Catch2WithMain)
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
add_test(NAME cli.strict_cdc_check
    COMMAND ${CMAKE_COMMAND}
        "-DEXE=$<TARGET_FILE:opencdc>"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/strict_cdc_check"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunAcceptance.cmake")
opencdc_cli_test(analyze_smoke 0 "Top     : top.*Instances: 8.*CDC     : 7 crossing path.*Rules   : 0 error violation.*1 path\\(s\\) at potential risk, 4 path\\(s\\) need review"
    analyze ${_smoke_project})
opencdc_cli_test(analyze_strict_review 5 "Strict CDC check: failed.*paths-need-review: 4.*paths-at-risk: 1"
    analyze ${_smoke_project} --require-clean --quiet)
opencdc_cli_test(analyze_strict_violations 3 "Strict CDC check: failed.*unknown-clock-crossings: 1.*violating-paths: 7"
    analyze ${PROJECT_SOURCE_DIR}/examples/cdc_rules/cdc_rules.ocdc.json --require-clean --quiet)
opencdc_cli_test(analyze_json 0 "JSON    : "
    analyze ${_smoke_project} --quiet --json ${CMAKE_CURRENT_BINARY_DIR}/smoke_result.json)
opencdc_cli_test(analyze_cdc_rules 3
    "CDC     : 12 crossing path.*Rules   : 5 error violation.*CDC-001.*CDC-004.*CDC-010.*Synchronizer structures:.*toggle"
    analyze ${PROJECT_SOURCE_DIR}/examples/cdc_rules/cdc_rules.ocdc.json)
opencdc_cli_test(missing_project 2 "PRJ-OPEN"
    analyze ${CMAKE_CURRENT_BINARY_DIR}/does_not_exist.ocdc.json)
opencdc_cli_test(analyze_cdc_advanced 3
    "CDC     : 16 crossing path.*11 synchronizer structure.*CDC-006.*async-fifo.*CDC-005.*CDC-007.*CDC-008.*CDC-004.*CDC-009.*S0 async-fifo.*S1 handshake"
    analyze ${PROJECT_SOURCE_DIR}/examples/cdc_advanced/cdc_advanced.ocdc.json)
opencdc_cli_test(analyze_schematics 3 "Schematics: 16 SVG file\\(s\\)"
    analyze ${PROJECT_SOURCE_DIR}/examples/cdc_advanced/cdc_advanced.ocdc.json -q
    --schematic-dir ${CMAKE_CURRENT_BINARY_DIR}/schematics)
opencdc_cli_test(analyze_waived 3 "Waiver application \\([0-9.]+ s\\) - 2 waiver\\(s\\).*3 rule hit\\(s\\) waived.*waived by W-CFG"
    analyze ${PROJECT_SOURCE_DIR}/examples/cdc_advanced/cdc_advanced_waived.ocdc.json)
opencdc_cli_test(analyze_reports 3 "HTML    : .*report.html.*CSV     : .*paths.csv, violations.csv, waivers.csv, outputs.csv"
    analyze ${PROJECT_SOURCE_DIR}/examples/cdc_advanced/cdc_advanced_waived.ocdc.json -q
    --html ${CMAKE_CURRENT_BINARY_DIR}/report/report.html --csv ${CMAKE_CURRENT_BINARY_DIR}/report)
opencdc_cli_test(no_subcommand 2 "")
opencdc_cli_test(analyze_vhdl 3
    "Language: vhdl.*CDC     : 16 crossing path.*11 synchronizer structure.*CDC-006.*S0 async-fifo"
    analyze ${PROJECT_SOURCE_DIR}/examples/vhdl/cdc_advanced/cdc_advanced_vhdl.ocdc.json)
opencdc_cli_test(analyze_mixed 0
    "Language: verilog-2001 \\+ vhdl.*Instances: 8.*CDC     : 7 crossing path.*1 path\\(s\\) at potential risk, 4 path\\(s\\) need review"
    analyze ${PROJECT_SOURCE_DIR}/examples/mixed/smoke/smoke_mixed.ocdc.json)
opencdc_cli_test(analyze_primitives 3
    "Clocks  : 4.*top.u_mmcm.CLKOUT0  \\[divider\\].*period=5ns \\(200 MHz\\).*top.u_mmcm.CLKOUT1  \\[divider\\].*period=20ns.*FE-PRIMITIVES.*CDC     : 11 crossing path\\(s\\), 9 synchronized.*Rules   : 1 error violation"
    analyze ${PROJECT_SOURCE_DIR}/examples/primitives/primitives.ocdc.json)
opencdc_cli_test(suggest_sdc 3
    "Suggested SDC: .*suggested.sdc \\(0 clock\\(s\\), 0 clock group\\(s\\), 0 TODO period\\(s\\); resolves 0 unknown"
    analyze ${PROJECT_SOURCE_DIR}/examples/primitives/primitives.ocdc.json -q
    --suggest-sdc ${CMAKE_CURRENT_BINARY_DIR}/suggested.sdc)
opencdc_cli_test(analyze_quartus_project 3
    "Language: systemverilog-2017 \\+ vhdl.*alias=pll\\|altera_pll_i\\|general\\[1\\].gpll~PLL_OUTPUT_COUNTER\\|divclk.*PRJ-QSF-SKIPPED.*table.mif.*Quartus project imported: 3 source\\(s\\).*CON-EXCLUSIVE-AS-ASYNC.*CDC     : 3 crossing path\\(s\\), 1 synchronized, 2 unsynchronized.*1 unsynchronized path\\(s\\) covered by a timing exception.*demo_top.cfg_mode"
    analyze ${PROJECT_SOURCE_DIR}/examples/quartus_project/demo.qpf)
opencdc_cli_test(analyze_vivado_project 0
    "Language: verilog-2001 \\+ vhdl.*Hierarchy:.*u_sync \\(demo_lib_sync\\).*PRJ-XPR-DISABLED.*PRJ-XPR-SKIPPED.*init.coe.*Vivado project imported: 2 source\\(s\\), 2 constraint file\\(s\\), top 'demo_top'.*CDC     : 2 crossing path\\(s\\), 1 synchronized, 1 unsynchronized"
    analyze ${PROJECT_SOURCE_DIR}/examples/vivado_project/demo.xpr)
opencdc_cli_test(clock_pairs 0
    "clk_a -> clk_b \\(asynchronous\\): 6 path\\(s\\), 6 synchronized, 4 need review"
    analyze ${PROJECT_SOURCE_DIR}/examples/smoke/smoke.ocdc.json -q)
add_test(NAME cli.waive
    COMMAND ${CMAKE_COMMAND}
        "-DEXE=$<TARGET_FILE:opencdc>"
        "-DEXAMPLE_DIR=${PROJECT_SOURCE_DIR}/examples/cdc_advanced"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/waive_work"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunWaive.cmake")
add_test(NAME cli.import_vivado
    COMMAND ${CMAKE_COMMAND}
        "-DEXE=$<TARGET_FILE:opencdc>"
        "-DEXAMPLE_DIR=${PROJECT_SOURCE_DIR}/examples/vivado_project"
        "-DQEXAMPLE_DIR=${PROJECT_SOURCE_DIR}/examples/quartus_project"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/import_work"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunImport.cmake")
set(_gowin_netlist_work "${CMAKE_CURRENT_BINARY_DIR}/gowin netlist work")
add_test(NAME cli.gowin_netlist_import
    COMMAND ${CMAKE_COMMAND}
        "-DEXE=$<TARGET_FILE:opencdc>"
        "-DWORK=${_gowin_netlist_work}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunGowinNetlistImport.cmake")
set_tests_properties(cli.gowin_netlist_import PROPERTIES FIXTURES_SETUP gowin_netlist_project)
add_test(NAME cli.waiver_audit
    COMMAND ${CMAKE_COMMAND}
        "-DEXE=$<TARGET_FILE:opencdc>"
        "-DEXAMPLE_DIR=${PROJECT_SOURCE_DIR}/examples/cdc_advanced"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/waiver_audit_work"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunWaiverAudit.cmake")
add_test(NAME cli.waiver_tutorial
    COMMAND ${CMAKE_COMMAND}
        "-DEXE=$<TARGET_FILE:opencdc>"
        "-DDOC=${PROJECT_SOURCE_DIR}/docs/tutorial-waivers.md"
        "-DEXAMPLE_DIR=${PROJECT_SOURCE_DIR}/examples/cdc_advanced"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/waiver_tutorial_work"
        "-DSETUP=${CMAKE_CURRENT_SOURCE_DIR}/cli/TutorialSetup.cmake"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunDocConsole.cmake")
add_test(NAME cli.readme
    COMMAND ${CMAKE_COMMAND}
        "-DEXE=$<TARGET_FILE:opencdc>"
        "-DDOC=${PROJECT_SOURCE_DIR}/README.md"
        "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/readme_work"
        "-DSETUP=${CMAKE_CURRENT_SOURCE_DIR}/cli/ReadmeSetup.cmake"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunDocConsole.cmake")
# the document runner itself: a right document passes, a wrong line or exit code fails
foreach(doc right wrong_line wrong_exit)
    add_test(NAME cli.doc_runner_${doc}
        COMMAND ${CMAKE_COMMAND} "-DEXE=$<TARGET_FILE:opencdc>" "-DDOC=${CMAKE_CURRENT_SOURCE_DIR}/cli/docs/${doc}.md"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cli/RunDocConsole.cmake")
endforeach()
set_tests_properties(cli.doc_runner_wrong_line cli.doc_runner_wrong_exit PROPERTIES WILL_FAIL TRUE)
opencdc_cli_test(vivado_clocks 3
    "Vivado clock report check .*1/1 report\\(s\\), 5 Vivado clock\\(s\\), 4 matched, 0 period mismatch\\(es\\), 0 unmatched"
    analyze ${PROJECT_SOURCE_DIR}/examples/primitives/primitives.ocdc.json
    --vivado-clocks ${PROJECT_SOURCE_DIR}/examples/primitives/vivado_clocks.rpt)

# ---- Installed tree (install rules, Qt deployment on Windows) ----
add_test(NAME package.install_smoke
    COMMAND ${CMAKE_COMMAND}
        "-DBUILD_DIR=${PROJECT_BINARY_DIR}"
        "-DCONFIG=$<CONFIG>"
        "-DPREFIX=${CMAKE_CURRENT_BINARY_DIR}/install_smoke/$<CONFIG>"
        "-DDATA_DIR=${OPENCDC_DATA_DIR}"
        "-DVERSION=${PROJECT_VERSION}"
        "-DGUI=$<TARGET_EXISTS:opencdc-gui>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/package/InstallSmoke.cmake")
set_tests_properties(package.install_smoke PROPERTIES LABELS package)

# ---- Benchmark regression (generated design, exact synchronizer census) ----
# tools/bench/gen_bench.py is deterministic; a 4-domain SoC with 128 blocks
# per domain has ~4.8k registers and every kind of link. Larger runs are
# documented in docs/benchmarks.md.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    set(_bench_dir "${CMAKE_CURRENT_BINARY_DIR}/bench/soc_4x128")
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
    add_test(NAME gui.cancellation COMMAND opencdc-gui --cancel-test ${_smoke_project})
    set_tests_properties(gui.cancellation PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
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
    if(WIN32)
        # Let the test find the Qt DLLs (and, through them, the platform plugins)
        # without running windeployqt first.
        set_tests_properties(gui.smoke gui.cdc_rules gui.cdc_advanced gui.cdc_advanced_waived gui.vhdl_mixed gui.project_edit gui.primitives gui.output_ports gui.waive_hit gui.waive_output gui.gowin_netlist_import PROPERTIES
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
