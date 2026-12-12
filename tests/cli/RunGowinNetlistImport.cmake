file(MAKE_DIRECTORY "${WORK}/Gowin Source" "${WORK}/written")
file(WRITE "${WORK}/board.gprj" [=[
<Project>
  <FileList>
    <File path="top.v" type="file.verilog" enable="1"/>
    <File path="Gowin Source/a.v" type="file.verilog" enable="1"/>
    <File path="Gowin Source/b.v" type="file.verilog" enable="1"/>
    <File path="clocks.sdc" type="file.sdc" enable="1"/>
  </FileList>
</Project>
]=])
file(WRITE "${WORK}/top.v" [=[
module top(input clk, input d, output q);
logic sample;
a first_stage(clk, d, sample);
b second_stage(clk, sample, q);
endmodule
]=])
file(WRITE "${WORK}/Gowin Source/a.v" "module source_a; endmodule\n")
file(WRITE "${WORK}/Gowin Source/b.v" "module source_b; endmodule\n")
file(WRITE "${WORK}/Gowin Source/a.vo" "module a(input clk, input d, output reg q); always @(posedge clk) q <= d; endmodule\n")
file(WRITE "${WORK}/Gowin Source/b.vo" "module b(input clk, input d, output reg q); always @(posedge clk) q <= d; endmodule\n")
file(WRITE "${WORK}/clocks.sdc"
    "create_clock -name ref_clk -period 10 [get_ports clk]\nset_input_delay -clock ref_clk 1 [get_ports d]\n")
file(WRITE "${WORK}/impl/board_process_config.json"
    "{\"TopModule\":\"top\",\"Verilog_Standard\":\"Vlg_Std_Sysv2017\"}\n")
configure_file("${WORK}/board.gprj" "${WORK}/auto_top.gprj" COPYONLY)
file(WRITE "${WORK}/impl/auto_top_process_config.json" "{\"Verilog_Standard\":\"Vlg_Std_Sysv2017\"}\n")

function(run expected_rc regex)
    execute_process(COMMAND "${EXE}" ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    set(all "${out}${err}")
    string(REGEX REPLACE "\r?\n" " " flat "${all}")
    if(NOT rc EQUAL expected_rc OR NOT flat MATCHES "${regex}")
        message(FATAL_ERROR "opencdc ${ARGN}: exit ${rc}, expected ${expected_rc}, pattern ${regex}\n${all}")
    endif()
endfunction()

set(project "${WORK}/board.gprj")
set(saved "${WORK}/written/saved.ocdc.json")
set(files --gowin-netlist "Gowin Source/b.vo" --gowin-netlist "${WORK}/Gowin Source/a.vo")
run(0 "FE-BLACKBOX-MODULE" analyze "${project}" -q)
run(2 "PRJ-GPRJ-NETLIST.*more than one selection" import "${project}" --gowin-netlist "Gowin Source/a.vo"
    --gowin-netlist "Gowin Source/./a.vo" -o "${WORK}/invalid.ocdc.json" --force)
if(EXISTS "${WORK}/invalid.ocdc.json")
    message(FATAL_ERROR "a project was written for an invalid selection")
endif()
run(0 "PRJ-GPRJ-NETLIST.*PRJ-GPRJ-NETLIST.*OpenCDC project written" import "${project}" ${files} -o "${saved}" --force)
file(READ "${saved}" cfg)
string(JSON first GET "${cfg}" sources 1)
string(JSON second GET "${cfg}" sources 2)
string(JSON sdc GET "${cfg}" constraints 0)
if(NOT first STREQUAL "../Gowin Source/a.vo" OR NOT second STREQUAL "../Gowin Source/b.vo" OR
   NOT sdc STREQUAL "../clocks.sdc")
    message(FATAL_ERROR "unexpected file selection:\n${cfg}")
endif()
run(0 "Clocks  : 1 .2/2 registers resolved.*PRJ-GPRJ-NETLIST.*Strict CDC check: passed"
    analyze --gowin-netlist "Gowin Source/a.vo" "${project}" --gowin-netlist "Gowin Source/b.vo" --require-clean -q)
run(0 "Clocks  : 1 .2/2 registers resolved.*Strict CDC check: passed" analyze "${saved}" --require-clean -q)
run(2 "PRJ-GPRJ-NETLIST.*requires a Gowin project" analyze "${saved}" ${files} -q)
