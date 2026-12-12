file(MAKE_DIRECTORY "${WORK}/exported" "${WORK}/constraints-directory.sdc")
file(REMOVE "${WORK}/generated.v" "${WORK}/generated.sdc")
file(WRITE "${WORK}/top.v" [=[
module top(input clk, input d, output reg q);
    always @(posedge clk) q <= d;
endmodule
]=])
file(WRITE "${WORK}/clock.sdc"
    "create_clock -name clk -period 10 [get_ports clk]\nset_input_delay -clock clk 0 [get_ports d]\n")
if(VENDOR STREQUAL "gowin")
    set(code PRJ-GPRJ-MISSING)
    set(manifest "${WORK}/board.gprj")
    set(original "${manifest}")
    file(MAKE_DIRECTORY "${WORK}/impl")
    file(WRITE "${WORK}/impl/board_process_config.json" [=[{"TopModule":"top"}]=])
    file(WRITE "${manifest}" [=[
<Project><FileList>
  <File path="top.v" type="file.verilog" enable="1"/>
  <File path="generated.v" type="file.verilog" enable="1"/>
  <File path="ignored.v" type="file.verilog" enable="0"/>
  <File path="clock.sdc" type="file.sdc" enable="1"/>
  <File path="generated.sdc" type="file.sdc" enable="1"/>
  <File path="ignored.sdc" type="file.sdc" enable="0"/>
</FileList></Project>
]=])
elseif(VENDOR STREQUAL "vivado")
    set(code PRJ-XPR-MISSING)
    set(manifest "${WORK}/board.xpr")
    set(original "${manifest}")
    file(WRITE "${manifest}" [=[
<Project>
  <FileSets>
    <FileSet Name="sources_1" Type="DesignSrcs">
      <Config><Option Name="TopModule" Val="top"/></Config>
      <File Path="$PPRDIR/top.v"/>
      <File Path="$PPRDIR/generated.v"/>
      <File Path="$PPRDIR/ignored.v"><FileInfo><Attr Name="AutoDisabled" Val="1"/></FileInfo></File>
    </FileSet>
    <FileSet Name="constrs_1" Type="Constrs">
      <File Path="$PPRDIR/clock.sdc"/>
      <File Path="$PPRDIR/generated.sdc"/>
      <File Path="$PPRDIR/ignored.sdc"><FileInfo><Attr Name="AutoDisabled" Val="1"/></FileInfo></File>
    </FileSet>
  </FileSets>
</Project>
]=])
elseif(VENDOR STREQUAL "quartus")
    set(code PRJ-QSF-MISSING)
    set(manifest "${WORK}/board.qsf")
    set(original "${WORK}/board.qpf")
    file(WRITE "${original}" [=[PROJECT_REVISION = "board"]=])
    file(WRITE "${manifest}" [=[
set_global_assignment -name TOP_LEVEL_ENTITY top
set_global_assignment -name VERILOG_FILE top.v
set_global_assignment -name VERILOG_FILE generated.v
set_global_assignment -name VERILOG_FILE ignored.v -remove
set_global_assignment -name SDC_FILE clock.sdc
set_global_assignment -name SDC_FILE generated.sdc
set_global_assignment -name SDC_FILE ignored.sdc -remove
]=])
elseif(VENDOR STREQUAL "diamond")
    set(code PRJ-LDF-MISSING)
    set(manifest "${WORK}/board.ldf")
    set(original "${manifest}")
    file(WRITE "${manifest}" [=[
<BaliProject title="board" default_implementation="impl">
  <Implementation title="impl">
    <Options top="top"/>
    <Source name="top.v" type="Verilog" type_short="Verilog"/>
    <Source name="generated.v" type="Verilog" type_short="Verilog"/>
    <Source name="ignored.v" type="Verilog" type_short="Verilog" excluded="TRUE"/>
    <Source name="clock.sdc" type_short="SDC"/>
    <Source name="generated.sdc" type_short="SDC"/>
    <Source name="ignored.sdc" type_short="SDC" excluded="TRUE"/>
  </Implementation>
</BaliProject>
]=])
else()
    message(FATAL_ERROR "unknown project fixture: ${VENDOR}")
endif()

function(run expected_rc regex)
    execute_process(COMMAND "${EXE}" ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    string(REGEX REPLACE "[\r\n]+" " " flat "${stdout}${stderr}")
    if(NOT rc STREQUAL "${expected_rc}" OR NOT flat MATCHES "${regex}")
        message(FATAL_ERROR "unexpected result for ${ARGN}, exit ${rc}\n${stdout}${stderr}")
    endif()
endfunction()

set(saved "${WORK}/exported/board.ocdc.json")
run(0 "${code}.*generated[.]v.*${code}.*generated[.]sdc.*OpenCDC project written"
    import "${original}" -o "${saved}" --force)
file(READ "${saved}" cfg)
string(JSON source_count LENGTH "${cfg}" sources)
string(JSON source GET "${cfg}" sources 1)
string(JSON sdc_count LENGTH "${cfg}" constraints)
string(JSON sdc GET "${cfg}" constraints 1)
if(NOT source_count EQUAL 2 OR NOT source STREQUAL "../generated.v" OR
   NOT sdc_count EQUAL 2 OR NOT sdc STREQUAL "../generated.sdc")
    message(FATAL_ERROR "the saved project changed its enabled source or constraint list\n${cfg}")
endif()

foreach(project IN ITEMS "${original}" "${saved}")
    run(1 "FE-FILE-NOT-FOUND.*generated[.]v.*Strict CDC check: failed" analyze "${project}" --require-clean -q)
endforeach()

file(WRITE "${WORK}/generated.v" "module generated; endmodule\n")
foreach(project IN ITEMS "${original}" "${saved}")
    run(1 "CON-OPEN.*Strict CDC check: failed" analyze "${project}" --require-clean -q)
endforeach()

file(WRITE "${WORK}/generated.sdc" "")
foreach(project IN ITEMS "${original}" "${saved}")
    run(0 "2/2 file[(]s[)].*Strict CDC check: passed" analyze "${project}" --require-clean -q)
endforeach()

string(JSON invalid SET "${cfg}" constraints 1 [=["../constraints-directory.sdc"]=])
set(directory_project "${WORK}/exported/directory.ocdc.json")
file(WRITE "${directory_project}" "${invalid}\n")
run(1 "constraints-directory.*CON-OPEN.*Strict CDC check: failed" analyze "${directory_project}" --require-clean -q)

file(READ "${manifest}" vendor_input)
string(REPLACE "generated.sdc" "constraints-directory.sdc" vendor_input "${vendor_input}")
file(WRITE "${manifest}" "${vendor_input}")
run(1 "${code}.*constraints-directory.*CON-OPEN.*Strict CDC check: failed"
    analyze "${original}" --require-clean -q)
