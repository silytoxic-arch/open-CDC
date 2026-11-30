# OpenCDC Analyzer

[![CI](https://github.com/silytoxic-arch/open-CDC/actions/workflows/ci.yml/badge.svg)](https://github.com/silytoxic-arch/open-CDC/actions/workflows/ci.yml)

FPGA clock-domain-crossing (CDC) static analysis tool for Verilog, VHDL and mixed designs. The **0.96.1** development version rejects malformed waivers and blocks strict CI acceptance on ignored constraint options and unverified protocols. Version 0.96.0 added an opt-in strict CDC check for CI. Version 0.95.0 added Gowin DVI TX clock-domain analysis for the Tang Nano 20K HDMI example. Version 0.94.0 added Gowin camera/FIFO/PLL coverage, Intel Native PHY RX domains and conservative resolved-net dependencies. Validation evidence and model limits are recorded in the [release checklist](docs/release-checklist.md), [0.96.1 verification](docs/progress/stage-96.1.md), [stage 95 report](docs/progress/stage-95.md) and [development plan](docs/development-plan.md).

The architecture is described in [docs/architecture.md](docs/architecture.md).

## What works today (stages 1–91)

| Feature | Status |
|---|---|
| Project file (`*.ocdc.json`) loading and validation | ✅ |
| Quartus projects (`.qpf`, `.qsf`): analyzed directly or imported (`opencdc import`): the revision's settings evaluated as Quartus does (sourced scripts, IP file lists `.qip` with `$::quartus(qip_path)`, Platform Designer systems by their generated `.qip`), design files with their VHDL libraries, include directories, macros, top parameters, SystemVerilog mode, SDC files; what is not read is reported. Constructs that are errors in (System)Verilog but that Quartus accepts are read as Quartus does, with a warning each: nets assigned in procedural blocks, names of a generate block used in its module, `always` blocks without an event control (combinational, as synthesis tools read them). Verified with the MiSTer framework (Template_MiSTer: Cyclone V with its HPS, three PLLs, 414 crossings) and a whole core on it (NES_MiSTer: SystemVerilog and VHDL, 457 instances, 3754 registers, 523 crossings) | ✅ |
| FuseSoC cores (`.core`, CAPI2): analyzed directly or imported: a target (`--target`, default `synth`, else `default`) with its filesets and their conditions (`tool_vivado ? (...)`), the dependency cores found below the core's directory (first), include files, `xdc`/`sdc` constraints, `vlogdefine`/`vlogparam`/`generic` parameters, `SYNTHESIS` defined for synthesis tools; lowRISC's `primgen` and the `icepll` generator written by OpenCDC, other generators reported. Verified with the lowRISC ibex demo system (Arty A7) and SERV's servant SoC on boards of every vendor | ✅ |
| Lattice Diamond projects (`.ldf`): analyzed directly or imported: the default implementation's design files, IPexpress modules by their generated HDL, preference files (`.lpf`: `FREQUENCY`/`PERIOD` clocks, `BLOCK PATH` between clock nets) and Synplify constraints, the top. Verified with the f32c SoC (ULX3S, ECP5) | ✅ |
| Gowin EDA projects (`.gprj`): analyzed directly or imported: the enabled design and SDC files, the top module, Verilog standard and include directories of the synthesis settings (`impl/*process_config.json`); without a top module, the root with the deepest hierarchy; Gowin cells (`CLKDIV`, `OSER4/8/10`, `IDES4/8/10`, LVDS buffers) modelled in Gowin projects. Verified with NESTang/RGB LCD/HDMI (Tang Nano 20K), PicoTiny (Tang Nano 9K) and OV5640 DVP/RGB (Tang Mega 138K) | ✅ |
| Vivado projects (`.xpr`): analyzed directly (CLI, GUI) or imported into an OpenCDC project (`opencdc import`): the sources, IP and block designs, VHDL libraries, Verilog headers, defines, generics, top and constraints (with their module scopes) of the current synthesis run; disabled, simulation-only, missing and unreadable files reported. Verified with the Vivado projects of ArtyS7-RPU-SoC, the Loongson chiplab SoC, the Fuxi SoC and five Zynq-7000 block design projects (same results as their hand-written projects) | ✅ |
| Verilog-2001/2005 parsing, preprocessing (`include/`define/`ifdef), elaboration (parameters, generate, instance arrays) via slang | ✅ |
| SystemVerilog interfaces: interface instances (with their own logic), modport/generic interface ports, interface arrays, ports passed down the hierarchy; verified on PULP `axi_cdc_intf` | ✅ |
| VHDL-93/2008 (own frontend): libraries and packages (`std`, `ieee` incl. `numeric_std`, `std_logic_arith`, `math_real`), generics, records, arrays and memories, functions/procedures, generate/block, component and entity instantiation, clocked processes in all common styles. Verified on open-logic, neorv32, PoC, OSVVM, surf and the microwatt POWER SoC (ECP5 and Arty A7 builds, the latter with the LiteX-generated LiteDRAM/LiteEth/LiteSDCard cores) | ✅ |
| Mixed Verilog/VHDL designs in both directions, with parameters/generics and ports converted across the border; VHDL records ↔ SystemVerilog packed structs, and VHDL element associations (`p.f`, `p(i)`, `p(h downto l)`) on Verilog ports | ✅ |
| Built-in models of vendor primitives, used when the design instantiates them without a definition: Xilinx UNISIM flip-flops/latches/buffers/SRLs/LUTs/block RAM/DDR/I-O delays/DSP48 slices, BSCANE2 (JTAG clock), XPM CDC macros, `xpm_fifo_async`, `xpm_fifo_sync` and XPM memories, MMCM/PLL clock generators (also Spartan-6 `PLL_BASE`/`PLL_ADV` and Spartan-3/6 `DCM_SP`/`DCM_CLKGEN`; outputs become clocks derived from the input clock, with periods from the multiply/divide parameters), GT transceivers (recovered/transmit clocks as clock sources of their own), Intel `altera_std_synchronizer`/`dcfifo`/`altsyncram`/`altddio`/`altpll`/`altera_pll`, the Cyclone IV E / 10 LP PLL atoms and the MAX 10 I/O atoms of `altera_gpio_lite`, Lattice ECP5/iCE40 PLLs, block RAMs and DDR cells, Gowin PLLs and block RAMs, Microchip PolarFire PLLs and clock buffers, Cologne Chip GateMate PLLs; also from VHDL via `unisim.vcomponents`, `xpm.vcomponents`, `altera_mf.altera_mf_components`, the Lattice (`ecp5u`, iCE40) and Gowin (`gw1n`, `gw2a`, …) `components` packages, or a locally declared component | ✅ |
| Module list and elaborated instance hierarchy | ✅ |
| Frontend diagnostics with file/line, including unsupported or erroneous code | ✅ |
| CLI `opencdc analyze`, with a JSON result | ✅ |
| Qt6 GUI: project explorer, design hierarchy, messages, source viewer with jump-to-source, run report; new/edit/save-as project (sources and their VHDL library, constraints, waivers, parameters, defines, include directories, options) | ✅ |
| RTL extraction into a word-level Design IR: registers with clock, async resets, sync reset (also written as a comparison, `if (rstn == 1'b0)`) and enable; latches; combinational cells; memories; instance tree | ✅ |
| `opencdc analyze --dump-ir`, and a JSON register list | ✅ |
| SDC/XDC subset: `create_clock`, `create_generated_clock`, `set_clock_groups`, `get_ports`/`get_pins`/`get_nets`/`get_clocks` (globs, bit selects, Vivado flip-flop pins by name `<reg>_reg/Q`, `C`, `D`, `CE`, `R`, `S`, `CLR`, `PRE` (e.g. ADI's `get_pins -hier *rst_sync_reg/PRE`), `get_clocks -of_objects [get_nets …]` in clock groups and `set_input_delay -clock`, clock-level `set_false_path` / `set_max_delay -datapath_only` (`-from [get_clocks a] -to [get_clocks b]`), abbreviated options such as `-of`) | ✅ |
| Register-level timing exceptions: `set_false_path` and `set_max_delay -datapath_only` between registers, pins, ports and clocks, with one side alone (`-to` reset pins) or mixed (`-from <clock> -to <registers>`); a crossing they cover whose clock relation is unknown is analyzed as asynchronous, with the constraint named; in Quartus constraints, plain names (`set_false_path -from {cfg[*]}`) are keeper collections. A crossing of a known clock relation that an exception covers keeps its verdict and shows the exception (declared quasi-static by the designer); the CLI counts them | ✅ |
| Vendor Tcl constraint scripts: `foreach`, `if`/`elseif`/`else`, `for`, `while`, `expr`, `llength`/`lindex`/`lappend`/`incr`, `get_property` (clock `PERIOD`, cell properties); `get_cells` returns flip-flops and instances, with `-hierarchical`, `-regexp` and `-filter` (`NAME`, `PARENT`, `REF_NAME`, `ORIG_REF_NAME`, `IS_SEQUENTIAL`, HDL attributes such as `ASYNC_REG`); netlist traversal with `get_pins`/`get_nets`/`get_cells -of_objects` (flip-flop pins `C D Q CE CLR PRE R S`, `REF_PIN_NAME`, `DIRECTION`, `IS_LEAF`, `IS_PRESET`, …). Verified with the constraint scripts shipped with alexforencich's verilog-ethernet (`axis_async_fifo.tcl`, `sync_reset.tcl`, `eth_mac_fifo.tcl`, `mii_phy_if.tcl`) | ✅ |
| Tcl procedures (`proc` with default and `args` parameters, `return`, `global`) and `source` (relative to the sourcing file, then the project's `tclSourceDirs`); all constraint files of an analysis share one interpreter, as in Vivado and Quartus | ✅ |
| Quartus SDC: `get_registers`/`get_keepers`/`get_nodes` and `get_cells`/`get_pins` with `|`-separated names (registers named after their HDL signal), `get_collection_size`, `foreach_in_collection`, `get_node_info -name`; pin paths into IP internals (`pll|auto_generated|pll1|clk[0]`) resolved to the IP's port; periods with units (`"40.000 ns"`, `{125 MHz}`); `derive_pll_clocks`; register-to-register `set_max_delay` and `-from *`. Verified with the Quartus scripts of verilog-ethernet's DE2-115 example; full names with `entity:instance` levels (`*altera_std_synchronizer:*|din_s1`) | ✅ |
| Source-synchronous inputs: an input timed against a virtual clock (`set_input_delay`) and captured by a clock of the same period is timed by STA, not a crossing (noted as `CDC-SOURCE-SYNC`) | ✅ |
| Scoped constraints (Vivado `read_xdc -ref <module>` / `SCOPED_TO_REF`): a constraint file run once in every instance of a module, with names relative to the instance and `get_ports` naming the instance's ports — as IP libraries ship them (open-logic, hdl-modules). From a script (`read_xdc -ref`, also `-cells`) or in the project (`{"file": "x.tcl", "ref": "module"}`). Abbreviated queries (`get_cell`, `get_pin`, …) are accepted, as in Vivado | ✅ |
| `current_instance` (names relative to an instance; `..`; reset by `current_instance` without an instance and at the end of each file; `get_ports` keeps naming the top-level ports, `get_ports -scoped_to_current_instance` the instance's pins), `get_ports -of_objects <nets>`. Flip-flop cells and pins are one per bit, named as Vivado names them (`x_reg[3]`, also `x_reg[0]` for a one-bit vector), also for `-filter {NAME =~ …}`. A port of an unpacked array type is one port per element, as in Vivado (`sfp_led[0]` for `output logic sfp_led[2]`, `sfp_rs[1][0]` for a bit of `output logic [1:0] sfp_rs[4]`) | ✅ |
| Output ports: an output timed against a clock (`set_output_delay -clock`) must be driven by registers (or inputs) of a clock synchronous to it; a driver of an asynchronous or unrelated clock is reported as `CDC-OUTPUT-CLOCK`. Forwarded clocks (`create_generated_clock` on the output port) and virtual clocks of the driver's period are synchronous; `set_false_path -to` the port exempts it | ✅ |
| Suggested constraints (`--suggest-sdc`, GUI *Export Suggested Constraints*, HTML report section): `create_clock` for clock inputs and GT/black-box clock pins without a constraint, `create_generated_clock` for fabric dividers, `set_clock_groups` for clock families whose relation is unknown — every guess marked TODO or VERIFY | ✅ |
| Constraint consistency checks: a generator configured for another input period (`CON-INPUT-PERIOD`), a constraint on a generator output that disagrees with the generator (`CON-PERIOD-MISMATCH`), overlapping clock groups or related clocks declared asynchronous (`CON-GROUP-*`); a single `-group` makes its clocks asynchronous to all others, as in SDC | ✅ |
| Vivado clock report cross-check (`--vivado-clocks`, project field `vivadoClockReports`, GUI project editor): `report_clocks` / `report_timing_summary` output read back, clocks matched by source pin or name, period mismatches (`VIV-PERIOD-MISMATCH`) and clocks only one side knows reported | ✅ |
| Clock domain analysis: register clock tracing through hierarchy, inverters, gating, clock muxes, dividers; clock relation matrix (same / synchronous / asynchronous / exclusive / **unknown**, with a reason for each pair) | ✅ |
| GUI Clock Domain Viewer (frequency, derived clocks under their master, period derivation such as `clk_in × 0.5`), JSON `clockAnalysis` section | ✅ |
| Sequential dependency graph: register inputs traced back through logic and hierarchy | ✅ |
| CDC path search between asynchronous / unknown-relation clocks; single-bit / multi-bit; control / data; full hierarchical path | ✅ |
| Synchronizer recognition: 1/2/3/N-flop chains (including vector shift registers and chains across modules) with checked conditions; data qualified by a synchronized enable/select, also when the source data is decoded into the enable, selects the qualifier, or is ANDed with it (`q <= req_sync & f(src)`, `q <= req_sync ? f(src) : 0`). Results are reported in three levels: structure recognized, necessary conditions verified, protocol conditions unverified | ✅ |
| Protocol synchronizers: toggle (pulse), Gray code (encoder and ±1 step proven), request/acknowledge handshake, asynchronous FIFO (memory + Gray pointers in both directions, or a write pointer committed through a handshake as in frame FIFOs), reset synchronizers; grouped into synchronizer structures (all crossings of one FIFO instance form one structure, and reconvergence among its pointers, requests and acknowledges is part of its protocol) | ✅ |
| Sources in any common encoding: UTF-8, UTF-16 with BOM, GB18030/GBK (Chinese comments of Windows editors), Windows-1252; converted to UTF-8 for analysis and the source viewer (`FE-ENCODING` note) | ✅ |
| Vivado IP from its configuration file (`.xci` in the sources, XML and JSON formats, and `.xcix` core containers): FIFO Generator (native and AXI-Stream, common or independent clocks: an asynchronous FIFO with Gray pointers and reset synchronizers), AXI4-Stream Data FIFO, Clocking Wizard (output clocks derived from the input, with Vivado's clock names `clk_out1_clk_wiz_0` and its MMCM/PLL pins `<instance>/inst/mmcm_adv_inst/CLKOUT0` (`plle2_adv_inst`) usable in constraints), Block Memory Generator (two-clock RAMs cross), one-clock datapath IP (CORDIC, floating point, ...), the 7-series DDR2/DDR3 memory interface (MIG: `ui_clk` derived from the system clock, named `clk_pll_i` as in Vivado; every user interface port in `ui_clk`), XADC Wizard, the UltraScale GTH/GTY Transceivers Wizard (user clocks of their own with Vivado-compatible `get_clocks -of_objects`, ports in their TX/RX user clock, DRP or free-running clock domain), the 7-series GTP/GTX/GTH Transceivers Wizard, the 10G/25G Ethernet PCS/PMA (`ten_gig_eth_pcs_pma`) the 10G/25G Ethernet subsystem as PCS/PMA (`xxv_ethernet`), the 1G/2.5G Ethernet PCS/PMA or SGMII (`gig_ethernet_pcs_pma`: transceiver, or SGMII over UltraScale LVDS with clocks derived from the reference), XAUI (`xaui`), 100G Ethernet CAUI-4 (`cmac_usplus`), the Clause 74 FEC (`ieee802d3_clause74_fec`), AXI DMA in direct register mode (`axi_dma`), AXI Clock Converter, AXI Crossbar (ports from the configuration for Verilog designs) and AXI Interconnect, the Block Memory Generator with an AXI4 interface, AXI GPIO/IIC/Timer/UART/Quad SPI (also with the AXI4 memory interface and the STARTUP primitive), block design Slice/Concat/Constant, Processor System Reset, Utility Vector Logic, AXI protocol/width/clock converters, data FIFOs and register slices, AXI BRAM Controller, AXI APB Bridge, AXI Interrupt Controller, AXI Ethernet Lite, the Zynq-7000 Processing System (fabric clocks named `clk_fpga_n` as in Vivado), the Zynq UltraScale+ MPSoC (PL clocks named `clk_pl_n`), SmartConnect, ILA, System ILA and VIO debug cores; Vivado block designs (`.bd`, JSON and the XML format of Vivado 2018.2 and earlier: the modules Vivado generates with its instance paths, interface nets expanded through the cells' port maps, the IP cells modelled from their configurations); ports from the IP's component file next to an XML `.xci` or from a VHDL component declaration of the IP; other IP (your own, a board vendor's) from its IP repository (`ipRepositories`: its `component.xml` and HDL) or from its output products (the generated HDL in `synth/` and `ipshared/`, or the simulation netlist; encrypted files are not used), or else by the clocks of its interfaces (`ASSOCIATED_BUSIF`, a warning: crossings inside such an IP are not analyzed) (see [docs/vivado-ip.md](docs/vivado-ip.md)). Verified with the 13 FIFO configurations of Digilent's vivado-library, two Digilent IP cores, five Pmod IP block designs and five Digilent board demos (Cmod A7, Nexys A7, and the XADC demos of Arty A7, Basys 3, Zybo Z7), and the 30 Transceivers Wizard configurations of SLAC's SURF library with the PGPv3 core and the PGPv3/PGPv2fc transceiver wrappers, and SURF's PGPv3 GTX/GTP wrappers with the 7-series wizard, and SURF's 10G Ethernet (MAC + PCS/PMA) on GTX/GTH 7 series, GTH UltraScale and GTH/GTY UltraScale+, SURF's 1G Ethernet on GTP7 and UltraScale LVDS, SURF's XAUI on GTH UltraScale and GTH/GTY UltraScale+, SURF's 100G CAUI-4 wrapper, SURF's PGPv4 GTY wrapper with the Clause 74 FEC, Digilent's usb2device with the AXI DMA, the Loongson NSCSCC AXI SoC with NonTrivialMIPS (AXI clock converter, crossbars, AXI block RAM, floating point IP), the Loongson chiplab SoC with open-la500 (AXI interconnect, MIG DDR3 over AXI, `.xcix` containers), the Fuxi block design SoC, six Zynq-7000 block designs, an Ultra96 MPSoC design, a MicroBlaze camera design on Spartan-7 and a Sobel video filter on the Zybo Z7 | ✅ |
| Modules defined nowhere (vendor IP cores without their HDL): an error with a hint, or black boxes with project option `"unknownModules": "blackbox"` (CLI `--blackbox-unknown`, GUI project settings) | ✅ |
| Every instance without a definition or built-in model is reported (`FE-UNRESOLVED-INSTANCE`), never silently a black box; a user module whose name differs from a vendor primitive only in case does not hide the primitive's model | ✅ |
| Asynchronous reset crossings (grouped per reset source and clock), reconvergence (bit-level, configurable depth), multi-bit incoherency, pulse loss (with clock periods), multi-domain logic | ✅ |
| Rules CDC-001 … CDC-010, all ten (specs in [docs/rules](docs/rules)) | ✅ |
| Tutorial [docs/tutorial-waivers.md](docs/tutorial-waivers.md): from a finding to a waiver that CI keeps checking; its commands and outputs are run as a test (`cli.waiver_tutorial`) | ✅ |
| Waiver audit for CI: `opencdc waivers <project> [--fail-on unused,expiring,expired,invalid] [--json …]` lists every waiver with its state and use count and fails (exit 4) on the given states | ✅ |
| Waiver expiry warnings: waivers that expire within `options.waiverExpiryWarningDays` (default 30) are reported (`WAIVER-EXPIRING`), also in the JSON (`expiresInDays`), the HTML report and the GUI | ✅ |
| Waivers written for you: **Waive...** in the GUI (rule violation or output crossing) or `opencdc waive <project> --fingerprint … --rule … --reason …`; by rule and path fingerprint, into the project's waiver file (created and added to the project when there is none). GUI Waivers view: state (active / unused / expiring / expired), uses, edit and remove (`opencdc waive --remove <id>`) | ✅ |
| GUI CDC Path Viewer, Rule Violation Viewer and Output Ports viewer (outputs driven asynchronously to their `set_output_delay` clock, waived or not; example `examples/output_ports`) with filters, details (structure, reconvergence, grouped registers), fix suggestions and jump-to-source | ✅ |
| CDC schematic: the path, the other sources of its destination logic, synchronizer stages, qualifier, reconvergence point and the whole synchronizer structure (FIFO, handshake), laid out left to right (own layered layout), colored by clock domain; zoom/fit, PNG/SVG export, double-click to source | ✅ |
| View linkage: path/violation selection drives the schematic; hierarchy tree with CDC path and issue counts per instance and an instance filter for the path table | ✅ |
| `opencdc analyze --schematic-dir <dir>`: one SVG schematic per path (no Qt needed) | ✅ |
| Waivers: by rule, path fingerprint, source/destination glob; reason required, optional expiry; waived hits stay visible everywhere ([docs/waivers.md](docs/waivers.md)) | ✅ |
| Crossings summarized by clock pair (paths, synchronized, violations, risk, review) in the CLI, the GUI run report, the HTML report and the JSON result (`clockPairs`) | ✅ |
| Reports: self-contained HTML (summary, stages, clocks, rules, every path with its schematic, structures, waivers with their state (active, expiring, unused, expired), diagnostics, unanalyzed constructs), CSV (paths, rule hits, waivers with their state, output crossings), JSON (streamed) — from the CLI and the GUI | ✅ |
| Scale: 10⁶ registers analyzed in ~19 s / 2.6 GB on 2 vCPUs; GUI tables are model/view ([docs/benchmarks.md](docs/benchmarks.md)) | ✅ |
| Install rules and packages: Windows ZIP + NSIS installer with the Qt and MSVC runtimes bundled, Linux TGZ/DEB; CI checks Windows GUI/CLI (MSVC `/W4 /WX`) and Linux/macOS CLI and core tests (warnings as errors); Clang and sanitizer presets are also available for local validation | ✅ |

Constructs that can't be modelled are listed as `IR-UNSUPPORTED-*` diagnostics and in the report's "not analyzed" table. They are never silently dropped.

When CDC analysis can't run (HDL errors, no clocks), the engine, the CLI, the JSON output (`"cdcAnalysisAvailable": false`) and the GUI say so explicitly, so partial output can't be mistaken for CDC results.

## Building

### Requirements

* CMake ≥ 3.25
* A C++20 compiler: Visual Studio 2022 (MSVC 19.3x+) on Windows. GCC ≥ 12 or Clang ≥ 17 work for development and CI.
* Python 3, needed by slang's build to generate sources.
* Qt ≥ 6.5 with the Widgets and Concurrent modules. Only the GUI needs Qt; configure with `-DOPENCDC_BUILD_GUI=OFF` to build without it.
* Internet access on first configure. Dependencies come from GitHub via FetchContent; see [third_party/README.md](third_party/README.md) for offline builds.

### macOS (Apple Silicon or Intel)

With the Xcode command line tools (`xcode-select --install`) and [Homebrew](https://brew.sh), one script installs the missing tools (CMake, Ninja, Qt, a current bash), builds Release, runs all tests, packages, and runs the real-project corpora:

```sh
bash tools/macos/build-macos.sh            # add --quick to skip the corpora
```

The logs go to `build-logs/` (`macos-summary.txt` is the short version), the packages to `dist/`: `OpenCDC-<version>-macos-<arch>.dmg` with `OpenCDC.app` (Qt deployed into the bundle by macdeployqt), the CLI `bin/opencdc` and `share/opencdc/` (docs, examples), and the same as a `.tar.gz`. By hand: `cmake --preset macos -DCMAKE_PREFIX_PATH=$(brew --prefix qt)`, then `cmake --build --preset macos-release` and `ctest --preset macos-release`. Add `-DOPENCDC_BUILD_GUI=OFF` at configure time for CLI/core development without Qt.

### Windows x64 / Visual Studio 2022

From a "x64 Native Tools Command Prompt for VS 2022" (or PowerShell):

```bat
set CMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64
cmake --preset windows-msvc
cmake --build --preset windows-msvc-release
ctest --preset windows-msvc-release
```

Use the `windows-msvc-debug` build/test presets for a Debug build. The binaries end up in `build/windows-msvc/bin/<Config>/`. To run the GUI outside of CTest, either put `C:\Qt\6.8.3\msvc2022_64\bin` on `PATH` or run `windeployqt opencdc-gui.exe`.

To verify everything in one step (Debug + Release with warnings as errors, all tests, packaging), run:

```bat
powershell -ExecutionPolicy Bypass -File tools\ci\verify-windows.ps1 -QtDir C:\Qt\6.8.3\msvc2022_64
```

The log is written to `build\verify-windows.log`, and the packages to `dist\`.

You can also open the folder in Visual Studio 2022 ("Open Folder"), which picks up `CMakePresets.json` automatically.

### Installing and packaging

```sh
cmake --install build/<preset> --config Release --prefix <dir>       # installed tree
cpack --config build/<preset>/CPackConfig.cmake -C Release -B dist    # packages
```

On Windows this produces `OpenCDC-<version>-windows-x64.zip`, and an NSIS installer when `makensis` is on `PATH`. The installer adds a Start-menu entry and can optionally add the CLI to `PATH`. The Qt runtime (deployed by windeployqt) and the Visual C++ runtime are next to the executables, so neither package needs a Qt installation or the VC++ Redistributable. Every CI run uploads these packages as build artifacts (Actions → the run → Artifacts). Programs are in `bin/`; `docs/`, `examples/` and `tools/` are next to it. On Linux, CPack produces a TGZ and a DEB that use the system Qt; data files go to `share/opencdc/`. The CTest test `package.install_smoke` installs the tree and runs the installed CLI and GUI.

### Linux (development)

```sh
cmake --preset linux-gcc            # or linux-clang
cmake --build --preset linux-gcc-release
ctest --preset linux-gcc-release
```

`linux-gcc-sanitize` builds the CLI and tests with AddressSanitizer, UndefinedBehaviorSanitizer and the checked libstdc++ (`_GLIBCXX_DEBUG`), and runs the same tests. Use `-j1` on machines with less than 8 GB of memory.

## Usage

```sh
opencdc --version
opencdc analyze examples/smoke/smoke.ocdc.json
opencdc analyze examples/smoke/smoke.ocdc.json --quiet --json result.json
opencdc analyze examples/async_fifo/afifo.ocdc.json --dump-ir afifo.ir
opencdc analyze examples/cdc_rules/cdc_rules.ocdc.json      # one example of every stage-4 rule
opencdc analyze examples/cdc_advanced/cdc_advanced.ocdc.json  # protocol synchronizers + one bug per stage-5 rule
opencdc analyze examples/cdc_advanced/cdc_advanced.ocdc.json -q --schematic-dir schematics   # SVG per path
opencdc analyze examples/cdc_advanced/cdc_advanced_waived.ocdc.json    # same design with two waivers
opencdc analyze examples/cdc_advanced/cdc_advanced.ocdc.json -q --html report.html --csv report/
opencdc analyze examples/primitives/primitives.ocdc.json      # MMCM (derived clocks with periods), XPM, block RAM
opencdc analyze my.ocdc.json -q --suggest-sdc suggested.sdc    # constraints for missing clocks and unknown relations
opencdc analyze examples/primitives/primitives.ocdc.json --vivado-clocks examples/primitives/vivado_clocks.rpt   # compare periods with Vivado
opencdc analyze examples/vivado_project/demo.xpr             # a Vivado project, as it is
opencdc import examples/vivado_project/demo.xpr -o demo.ocdc.json   # ... or as an OpenCDC project to edit and keep
opencdc analyze examples/quartus_project/demo.qpf            # a Quartus project (its first revision)
python3 tools/bench/gen_bench.py soc --domains 8 --blocks 1250 --out bench/soc_100k   # benchmark design
opencdc-gui examples/smoke/smoke.ocdc.json
```

What the examples give (from the repository root; these blocks are run by the test suite, `cli.readme`, so they stay true — `...` stands for lines or parts of lines left out):

```console
$ opencdc analyze examples/smoke/smoke.ocdc.json -q
...
Clocks  : 2 (15/15 registers resolved)
...
CDC     : 7 crossing path(s), 6 synchronized, 1 unsynchronized, 6 synchronizer structure(s)
Rules   : 0 error violation(s), 0 warning violation(s), 1 path(s) at potential risk, 4 path(s) need review
  clk_a -> clk_b (asynchronous): 6 path(s), 6 synchronized, 4 need review
```

Waived hits are not counted as violations; exit code 3 means error violations remain:

```console
$ opencdc analyze examples/cdc_advanced/cdc_advanced_waived.ocdc.json -q
...
  [completed] Waiver application ... - 2 waiver(s) from 1 file(s); 3 rule hit(s) waived, 0 expired, 0 unused
...
Rules   : 3 error violation(s), 0 warning violation(s), 1 path(s) at potential risk, 1 path(s) need review, 3 hit(s) waived
(exit code 3)
$ opencdc waivers examples/cdc_advanced/cdc_advanced_waived.ocdc.json --fail-on unused,expired,invalid
...
Waivers : 2 from 1 file(s): 2 active, 0 expiring, 0 unused, 0 expired; 0 invalid entr(y/ies) or file problem(s)
...
Audit   : passed
```

Vendor primitives are modelled: the MMCM's output clocks are derived from its input with their periods:

```console
$ opencdc analyze examples/primitives/primitives.ocdc.json -q
...
  top.u_mmcm.CLKOUT0  [divider] ... master=clk_in period=5ns (200 MHz) = clk_in x 0.5 ...
  top.u_mmcm.CLKOUT1  [divider] ... master=clk_in period=20ns (50 MHz) = clk_in x 2 ...
...
  info[FE-PRIMITIVES]: built-in models used for vendor primitives: BUFG, MMCME2_ADV, RAMB36E1, xpm_cdc_gray
...
Rules   : 1 error violation(s), 1 warning violation(s), 0 path(s) at potential risk, 0 path(s) need review
(exit code 3)
```

A Vivado project is analyzed as it is: the files of its current synthesis run, and what was left out is said:

```console
$ opencdc analyze examples/vivado_project/demo.xpr -q
...
...demo.xpr: info[PRJ-XPR-DISABLED]: 1 disabled source(s) of the project not read, as in Vivado
...demo.xpr: info[PRJ-XPR-SKIPPED]: 1 file(s) of the project are not read by OpenCDC (memory initialization, IP-internal and simulation files)
    note: $PPRDIR/mem/init.coe
...demo.xpr: info[PRJ-XPR-IMPORT]: Vivado project imported: 2 source(s), 2 constraint file(s), top 'demo_top' (source set 'sources_1', constraint set 'constrs_1')
...
CDC     : 2 crossing path(s), 1 synchronized, 1 unsynchronized, 2 synchronizer structure(s)
...
```

The CLI exit codes are:
* 0: no errors and no error-severity CDC violations.
* 1: the analysis reported errors (HDL or constraint).
* 2: usage or project-file problems.
* 3: error-severity CDC rule violations were found that are not waived.
* 4: `opencdc waivers --fail-on …`: a waiver is in one of the given states.
* 5: `opencdc analyze --require-clean` found blockers and no higher-priority usage error, analysis error, or error-severity CDC violation.

Use the strict check in CI when warnings, paths that need review, or known analysis coverage gaps must fail the build.

```sh
opencdc analyze project.ocdc.json --require-clean --json result.json --quiet
```

The check rejects analysis warnings and incomplete stages, missing clocks or CDC results, unsupported RTL, unresolved register clocks, omitted primitive connections or parameters, unmatched constraint targets, unknown or unsupported constraint options, assumed clock relations, excluded connections or sources, combinational loops, and unresolved CDC findings. Active waivers still apply to the rule hits they cover. Unknown clock relations, analysis coverage gaps and unverified protocol conditions remain independent blockers. A path exception with `-quiet` can log an ignored option as informational. Strict policy version 2 reports it under `ignored-constraint-options`. It also blocks paths with unverified protocol conditions, such as qualified data with unchecked source stability, under `unverified-protocol-paths`. Review the path’s `unverifiedConditions` in the JSON report.

With `--require-clean`, the JSON report adds `acceptance` with `policyVersion`, `passed`, and `blockers`. Each blocker has a stable `code`, a `count`, and a human-readable `message`. CI can use the exit code and archive the report even when the check fails. A pass means that this analysis reported none of the listed blockers. Hardware signoff still requires evidence for the applicable protocols, constraints, and device implementation.

A literal `-group` on the line immediately following `set_clock_groups` is a separate Tcl command when the preceding newline has no continuation. OpenCDC reports `CON-CLOCK-GROUP-CONTINUATION` and skips the incomplete clock grouping. Put the groups on one line or add a backslash immediately before each continued newline.

In the HTML report, a design with more than 5000 paths lists only the paths that need attention: those with rule hits, or a status other than safe. The CSV and JSON outputs always contain every path.

### Project file

```json
{
  "format": "opencdc-project",
  "version": 1,
  "name": "smoke",
  "top": "top",
  "language": "verilog-2001",
  "sources": ["rtl/sync_2ff.v", "rtl/top.v"],
  "includeDirs": ["rtl/include"],
  "defines": {"WIDTH": "8", "USE_FIFO": null},
  "constraints": ["constraints/clocks.sdc", {"file": "lib/olo_base_cc_bits.tcl", "ref": "olo_base_cc_bits"}],
  "options": {"unknownClockRelation": "report", "minSyncStages": 2, "reconvergenceDepth": 2},
  "waivers": ["waivers.json"],
  "vivadoClockReports": ["impl/clocks.rpt"],
  "tclSourceDirs": ["syn/quartus"],
  "ipRepositories": ["../ip_repo"]
}
```

A source ending in `.f` is a Verilog file list, as simulators and many IP libraries use them (the `Makefile`s of Alex Forencich's taxi library name `taxi_eth_mac_1g_rgmii_fifo.f`). Its entries are relative to the list's directory: source files, nested lists (`other.f`, `-f other.f`, `-F other.f`), `+incdir+dir` and `+define+NAME=value`. Comments (`//`, `#`) are skipped, and other options (`-v`, `-y`, `+libext+`) are reported. A file named by several lists, or by a list and directly, is read once, where it is first named. `PRJ-FILELIST` gives the number of sources read from lists. A list that cannot be read is an error.

`options.unknownClockRelation` sets how clock pairs with an unknown relation are treated. These are pairs from independent sources that no constraint relates.
* `report` (default): analyze them as asynchronous and flag them for review.
* `assume_async`: analyze them as asynchronous without the review flag.
* `assume_sync`: treat them as synchronous.

Different clock names alone never make two clocks asynchronous.

A clock-level `set_false_path` or `set_max_delay -datapath_only` between two clocks makes them asynchronous for the analysis, also when they are derived from the same source (two outputs of one PLL): their paths are not timed, so the crossings between them are checked, as Vivado's `report_cdc` does. Register-level exceptions do not change clock relations.

`options.minSyncStages` (default 2) is the minimum flop-chain length accepted by CDC-002, and the minimum reset synchronizer length for CDC-006.

`options.topSelection` applies when `top` is not given: `all` (default) analyzes every root module (one that no other module instantiates); `deepest` analyzes only the root with the deepest hierarchy, then the most instances (`FE-AUTO-TOP` names it and the roots left out), as a synthesis tool elaborates one top. `options.gowinPrimitives` (default false) models the Gowin cells with generic names (`CLKDIV`, `OSER10`, …, see [docs/primitives.md](docs/primitives.md)). Both are set when a Gowin project is imported.

`verilogFilesSystemVerilog` (optional, with `"language": "systemverilog-2017"`): `.v` files are read as SystemVerilog too, as Gowin EDA does with its SystemVerilog setting. By default a `.v` file of a SystemVerilog project keeps the Verilog-2005 keywords, as in Vivado, so that a Verilog signal named `logic` or `int` stays an identifier.

`waivers` lists waiver files (see [docs/waivers.md](docs/waivers.md)).

`vivadoClockReports` (optional) lists outputs of Vivado `report_clocks` (or `report_timing_summary`). Their clocks are matched to the clock model by source pin or name, and differing periods are reported as `VIV-PERIOD-MISMATCH`. The CLI option `--vivado-clocks <file>` adds a report for one run.

`tclSourceDirs` (optional) lists directories searched for relative `source` paths in constraint scripts, after the directory of the sourcing file. Set it to the directory Quartus or Vivado runs the scripts from when the scripts are written relative to it (e.g. `source ../lib/eth/syn/quartus/eth_mac_1g_rgmii.sdc`). All constraint files of a project share one Tcl interpreter, so procedures defined in one file can be called in the files listed after it.

A `constraints` entry `{"file": …, "ref": "<module>"}` is a scoped constraint file, as Vivado's `read_xdc -ref`: it is run once in every instance of the module (or for the top module itself), each run with its own Tcl variables, with object names relative to the instance (`get_cells s1_reg`), `get_ports` naming the instance's ports, and `-hierarchical` searching below the instance only. A module the design does not instantiate is noted (`CON-UNMATCHED`, info). In the GUI project settings the module is the second column of the constraints table. In a scoped file, `current_instance` moves within the instance only.

`ipRepositories` (optional) lists Vivado IP repositories (`ip_repo_paths`). An IP given as `.xci` that OpenCDC does not model is looked up there by its `component.xml`, and its HDL is analyzed (see [docs/vivado-ip.md](docs/vivado-ip.md)).

`options.unknownModules` (default `error`) sets what happens with instances of modules defined nowhere, typically vendor IP cores whose generated HDL is not in the sources: `error` stops before CDC analysis (the message says how to add the IP's HDL), `blackbox` analyzes them as black boxes with a warning each — their outputs have no clock domain, so crossings through them are not checked.

`options.reconvergenceDepth` (default 2, range 0–8) bounds CDC-005 reconvergence and CDC-008 multi-bit output analysis after the final synchronizer stage.

Output ports are checked when `set_output_delay -clock <clk>` names the clock the receiver samples them with: every register or input with a clock domain that drives the port must be synchronous to that clock (`CDC-OUTPUT-CLOCK` otherwise, one warning per constraint and driver clock). `set_false_path -to [get_ports …]` exempts a port (with `-from [get_clocks …]`, only the drivers of those clocks); a waiver for rule `CDC-OUTPUT-CLOCK` covers a reviewed one (see [docs/waivers.md](docs/waivers.md)). The JSON result (`cdc.outputCrossings`) and the HTML report list them.

Input ports take part in CDC analysis only when `set_input_delay -clock <clk>` assigns them a clock domain. Otherwise they are listed as `CDC-NO-DOMAIN`. Asynchronous resets are the exception: an input without a clock domain that drives asynchronous reset pins is asynchronous to every clock, and its release is checked by CDC-006. Declare a reset that is synchronized outside the design with `set_input_delay -clock`.

Paths are relative to the project file. All sources form one compilation unit, in the order listed, as in FPGA vendor tools. `language` is one of `verilog-2001`, `verilog-2005` or `systemverilog-2017`; without it, a project that has `.sv`/`.svh` sources uses `systemverilog-2017`, otherwise `verilog-2001`. In Verilog modes, SystemVerilog keywords such as `logic` and `bit` are accepted as identifiers.

#### Vivado projects

A Vivado project (`.xpr`) can be given wherever a project is expected (`opencdc analyze`, `opencdc waivers`, the GUI's *Open Project*): it is imported each time from the files of its current synthesis run, so the analysis follows the project as it is edited in Vivado. `opencdc import <project.xpr> [-o <project.ocdc.json>] [--force]` writes it as an OpenCDC project instead, to add waivers, options or files Vivado adds by script; in the GUI, *Save As* does the same. A Vivado project itself is never written. The import takes:
* the sources of the current synthesis run's source set that are used in synthesis and not disabled (HDL, `.xci`/`.xcix`, `.bd`), in the project's order, with each VHDL file's library (the project's default library `xil_defaultlib` when none is set); IP in a file set of its own, unless a listed block design or core container brings it;
* Verilog headers (`.vh`, `.svh`, `.h`, files marked as global includes) as include directories, not sources: Vivado finds them by name;
* the top module, Verilog defines, include directories (`VerilogDir`) and generics of the source set;
* the run's constraint files (XDC, SDC, Tcl) used in synthesis or implementation, scoped to their module when Vivado scopes them (`SCOPED_TO_REF`); a file scoped to a cell only is not read (`PRJ-XPR-SCOPED`);
* the project's IP repositories.

What is left out is reported: missing files (`PRJ-XPR-MISSING`, warning), netlists (`PRJ-XPR-NETLIST`, warning: OpenCDC reads HDL), disabled sources (`PRJ-XPR-DISABLED`), and memory initialization, simulation-only and other files (`PRJ-XPR-SKIPPED`). Paths use Vivado's variables (`$PPRDIR`, `$PSRCDIR`, `$PGENDIR`, `$PIPUSERFILESDIR`, ...), resolved against the `.xpr`'s directory. Files that a build script adds to the project after it is opened (as in Loongson's chiplab, which adds the CPU) are not in the `.xpr`: import the project and add them to the OpenCDC project.

#### Quartus projects

A Quartus project (`.qpf`: its first revision; or a revision's `.qsf`) can be given wherever a project is expected, as a Vivado project; `opencdc import` writes it as an OpenCDC project. The revision's settings are a Tcl script: they are evaluated with the commands Quartus' settings files use (`set`, `source`, `file join`, `join`, `list`, `regexp`, `string`, ...), with `$::quartus(qip_path)` (the directory of the IP file list being read, with a trailing `/`) and `$quartus(version)` (from `LAST_QUARTUS_VERSION` or the `.qpf`). Bus indices such as `-to SDRAM_A[0]` are names, as in Quartus. The import takes:
* the design files (`VERILOG_FILE`, `SYSTEMVERILOG_FILE`, `VHDL_FILE` with its `-library`) in order, through IP file lists (`QIP_FILE`); a Platform Designer system (`QSYS_FILE`) or IP variation (`IP_FILE`) by the `.qip` Quartus generated for it (`<name>/synthesis/<name>.qip`); one that is not generated is reported (`PRJ-QSF-NOT-GENERATED`);
* include directories (`SEARCH_PATH`, the directories of `VERILOG_INCLUDE_FILE`s), macros (`VERILOG_MACRO`), top-level parameters (`set_parameter` without `-to`), the top (`TOP_LEVEL_ENTITY`); SystemVerilog mode when a file is read as SystemVerilog (`SYSTEMVERILOG_FILE`, also for a `.v` file) or `VERILOG_INPUT_VERSION` says so;
* the timing constraints (`SDC_FILE`).

The Transceiver Native PHY (Arria V, Cyclone V) and Transceiver Reconfiguration Controller variations are analyzed with built-in models of their cores: the files their `.qip` lists below the variation's own directory (the generated `altera_xcvr_native_av` and its device atoms) are not read (`PRJ-IP-MODEL`); the TX parallel clock `tx_std_clkout` is derived from the selected reference clock at the data rate over the PCS-PMA width, with Quartus' name `…|txpmalocalclk` (see [docs/primitives.md](docs/primitives.md)). Standard PCS RX channels each have an independent recovered clock; RX parallel data belongs to the connected `rx_std_coreclkin` domain. The reference clock does not make RX synchronous. Nonstandard datapaths retain unknown data domains; serial decoding and CDR lock modes are not simulated.

Reported: missing files (`PRJ-QSF-MISSING`), AHDL, schematics and netlists (`PRJ-QSF-UNSUPPORTED-FILE`), memory initialization and other files (`PRJ-QSF-SKIPPED`), Tcl commands not evaluated (`PRJ-QSF-TCL`), a script run before compilation that may generate files (`PRJ-QSF-PRE-FLOW`, e.g. MiSTer's `build_id.v`: compile once in Quartus, or run the script, before the analysis), the other revisions (`PRJ-QSF-REVISION`).

Quartus accepts some constructs that (System)Verilog does not; OpenCDC reads them as Quartus does, with a warning each, and analyzes the design:
* a net assigned in a procedural block (`wire x; always_comb x = ...`, or an output port without a type, `output [7:0] q` assigned in `always`): read as a variable (`FE-NET-PROCEDURAL-ASSIGN`); an `inout reg` port assigned procedurally is read as an output;
* a name declared in a generate block and used outside it in the module: its declaration is read in the module (`FE-GENERATE-SCOPE`).
* a compiler directive inside a module (`` `default_nettype none`` after the port list): applied after the module ends (`FE-DIRECTIVE-IN-MODULE`);
* a `defparam` of a parameter the built-in model of a megafunction does not declare (the MegaWizard's `lpm_hint`, `port_*` of `altpll`): ignored, as a parameter override in `#(...)` is (`FE-PRIMITIVE-PARAM`, info).

`while` loops are unrolled as synthesis tools do: a trial run in which every iteration runs finds the iteration where the condition must have become false (`value >>= 1` until `value == 0` ends after the value's width: Intel's `clogb2` called with a value of the design); up to it, each iteration runs under the conditions so far. A loop whose end is not found within 4096 iterations is reported (`IR-UNSUPPORTED-LOOP`). A shift by a constant amount is wiring, not logic, in the IR and in the CDC paths.

#### Gowin projects

A Gowin EDA project (`.gprj`) can be given wherever a project is expected, as a Vivado or Quartus project; `opencdc import` writes it as an OpenCDC project. The import takes:
* the enabled design files of the file list (`file.verilog`: `.v`, `.sv`, and `.vo`; `file.vhdl`) in order, and the timing constraints (`file.sdc`);
* from the synthesis settings in the project's `impl` directory (`impl/<project>_process_config.json`, or `impl/project_process_config.json` of older Gowin EDA versions): the top module (`TopModule`), the Verilog standard (`Verilog_Standard`: `Vlg_Std_Sysv2017` reads every Verilog file as SystemVerilog 2017, `.v` files included; `Vlg_Std_2001` reads Verilog 2001), the include directories (`IncludePath`);
* without a top module, Gowin EDA chooses the top itself: OpenCDC analyzes the root module with the deepest hierarchy (`options.topSelection: deepest`, `FE-AUTO-TOP`);
* the Gowin cell models (`options.gowinPrimitives`).

Gowin models include `SP` RAM and a restricted static GW5 PLL configuration. The Gowin FIFO 3.0 CDC model supports standard equal-width, independent-clock configurations with optional occupancy counts, a single constant almost-empty threshold, and B-SRAM registered reads. OpenCDC checks the adjacent `.ipc` against the protected source's public wrapper. The Gowin DVI TX 1.0 model uses the wired RGB capture and TMDS launch clocks. See [primitive limits](docs/primitives.md) and the [Gowin HDMI validation](docs/progress/stage-95.md).

Reported: missing files (`PRJ-GPRJ-MISSING`), disabled files, physical constraints (`.cst`), analyzer configurations (`.gao`) and other files (`PRJ-GPRJ-SKIPPED`), unreadable settings (`PRJ-GPRJ-CONFIG`). In Gowin SDC files, `//` starts a comment, also after a command; `report_timing` and the other reporting commands are ignored.

Gowin `get_pins` also resolves an exact original hierarchy path when the post-layout netlist stores that path as one escaped instance. Direct matches take precedence, and multiple flattened matches leave the target unresolved. See the [Cam2DVI clock pin verification](docs/progress/stage-gowin-flat-netlist-clock-pins.md).

To use a generated Verilog netlist, repeat `--gowin-netlist <file.vo>` on `opencdc analyze` or `opencdc import` with a `.gprj` input. Paths can be absolute or relative to the Gowin project directory. OpenCDC replaces the enabled `.v` or `.sv` with the same directory and filename stem at its position in the source list. Each selection is reported as `PRJ-GPRJ-NETLIST`. In Qt, use **File → Open Gowin Project with Netlists**. Use **Add Netlists** for each directory, then click **Open**. **Save Project As** records the selected sources in the `.ocdc.json` file.

For Cam2DVI, select the public `src/video_frame_buffer/Video_Frame_Buffer_Top.vo` and `src/ddr3_memory_interface/DDR3MI_400M.vo` when opening `cam2dvi.gprj`. The board analysis uses the original `TMDS_60HZ.sdc` and reports the PHY timing and calibration gap for Strict CDC. See the [Gowin netlist import verification](docs/progress/stage-gowin-netlist-import.md).

Verified with NESTang on the Tang Nano 20K (GW2AR-18C: rPLL, CLKDIV, OSER10 HDMI output; 122 instances, 638 registers, all clocks resolved). An `input reg` port that its module assigns (NESTang's autofire) is read as an output (`FE-NET-PROCEDURAL-ASSIGN`).

#### FuseSoC cores

A FuseSoC core file (`.core`, CAPI2) can be given wherever a project is expected; `opencdc import` writes it as an OpenCDC project, `--target <name>` selects its target (default: `synth` if the core has one, else `default`). The import follows FuseSoC, without running it:
* the cores: every `.core` below the directory of the given core (`.git`, `build` and `node_modules` skipped); of several versions of a core, the highest; dependencies use their `default` target, and come before the files of the core that depends on them;
* the target's filesets (and `filesets_append`), with the conditions `[!]flag ? (...)` evaluated for the flags `tool_<tool>` (the target's `default_tool`, else its `flow`, else `vivado`), `target_<name>` and `is_toplevel`, also in file names (`"tool_quartus? (ram_quartus.sv)" : {...}`); YAML anchors and merge keys (`<<: *default_target`) are read;
* file types `systemVerilogSource*`, `verilogSource*`, `vhdlSource*` (the VHDL library from `logical_name`), include files (`is_include_file`, `include_path`, `copyto`) as include directories, `xdc`, `sdc` and Lattice `LPF` as constraints; the other types (pin files `PCF`, `CST`, ...) are counted (`PRJ-CORE-SKIPPED`);
* the target's `parameters`: `vlogdefine` as macros, `vlogparam` and `generic` as top-level parameters (`str` and `file` quoted, `bool` as 1/0); for a synthesis tool (Vivado, Yosys and the flows on it) the macro `SYNTHESIS` is defined, as the tool defines it, so code for simulation only is left out;
* generators (with the parameters the target gives them, `generate: [ice40pll: {freq_out: 16}]`): OpenCDC writes the output of lowRISC's `primgen` itself (`prim_pkg` with one implementation per technology library found, and each abstract primitive `prim_<name>` selecting its implementation by `PRIM_DEFAULT_IMPL`, generic by default) and of `icepll` (the iCE40 PLL dividers that IceStorm's `icepll` chooses for `freq_in` → `freq_out`, as `pll.vh` to include or, with `module: true`, a module `pll`); the files written are listed (`PRJ-CORE-GENERATED`). Other generators are programs and are not run (`PRJ-CORE-GENERATOR`): run `fusesoc run --setup` and list the generated files in an OpenCDC project.

Reported: dependencies not found (`PRJ-CORE-MISSING-DEP`), core files that cannot be read (`PRJ-CORE-UNREADABLE`), a missing target (`PRJ-CORE-TARGET`, error). Files written by OpenCDC are in the system's temporary directory.

Verified with the lowRISC ibex demo system (Arty A7: 60 cores, 160 sources, `primgen`; the debug module's two JTAG TAPs; 26 crossings between TCK and the system clock, all synchronized). SystemVerilog `inside` and `case ... inside` (values, wildcard values, ranges `[a:b]` with `$`) are analyzed. All `BSCANE2` instances give the one JTAG TCK of the device: a single clock, named after the first instance, the others as aliases.

Also verified with SERV's servant SoC (`servant.core`, 40 board targets): the targets of Xilinx (`PLLE2_BASE`, `MMCME2/4`, Spartan-6 `PLL_BASE`, Spartan-3E `DCM_SP`), Lattice (iCE40 with `icepll`, ECP5), Intel (`altpll`, Cyclone 10 LP `cyclone10lp_pll`, Cyclone V HPS) Gowin, Microchip (PolarFire `PLL`, `CLKINT`) and Cologne Chip (GateMate `CC_PLL`) boards analyze without errors. An output net port with a value (`output wire o_led2 = 1'b0`, SERV's Go Board top), which (System)Verilog does not allow, is read as a continuous assignment, as synthesis tools read it (`FE-PORT-NET-DEFAULT`). `$size` of an instance array (`.PORTS($size(xfcp_sw_us))` with the interface array `taxi_axis_if xfcp_sw_us[2]()`, taxi's KC705 example) is not a value in (System)Verilog; it is replaced by the size written in the declaration, as Vivado evaluates it (`FE-SIZE-INSTANCE-ARRAY`). A hierarchical name in a constant expression (a parameter of an interface instance: `.DATA_W(axis_qsfp_tx[0].DATA_W)`) is accepted, as by Vivado. Two Yosys idioms are read as Yosys reads them: a unary operator applied directly to another unary operation (`!&(cnt)`, which (System)Verilog requires to be parenthesized: `FE-UNARY-OPERAND`), and a part select whose bounds are loop variables as an operand of `==`/`!=` (`last_byte[i:0] == 0` in an unrolled `for`: `FE-VARIABLE-RANGE`; elsewhere the width matters and it stays an error).

#### Lattice Diamond projects

A Lattice Diamond project (`.ldf`) can be given wherever a project is expected; `opencdc import` writes it as an OpenCDC project. Its default implementation is imported:
* the design files in order (Verilog, SystemVerilog, VHDL with the library of `<Options lib="..."/>`), except those marked `excluded`;
* an IPexpress module (`.ipx`) by the HDL it generated (its `top_level_verilog` or `top_level_vhdl` file);
* the constraints: preference files (`.lpf`) and Synplify constraints (`.sdc`, `.fdc`);
* the top: the implementation's `top`, else its `def_top`, else the source marked `top_module`.

Reported: missing files (`PRJ-LDF-MISSING`), excluded and other files (`PRJ-LDF-SKIPPED`), IP modules without generated HDL (`PRJ-LDF-IPX`), the implementations not imported (`PRJ-LDF-IMPLEMENTATION`).

Preference files (`.lpf`, also listed directly in an OpenCDC project) are read for their timing preferences: `FREQUENCY PORT|NET "<name>" <value> MHZ` and `PERIOD PORT|NET "<name>" <value> NS` define clocks; `BLOCK PATH FROM CLKNET "a" TO CLKNET "b"` (also `PORT`, `NET`, `CELL` endpoints) is a false path, so the two clocks are checked as asynchronous. Other timing preferences (`MULTICYCLE`, `MAXDELAY`, `INPUT_SETUP`, the global `FREQUENCY`, ...) are listed in one `CON-LPF-IGNORED` note; physical preferences (`LOCATE`, `IOBUF`, `SYSCONFIG`, ...) are skipped. `BLOCK INTERCLOCKDOMAIN PATHS` is not read (`CON-LPF-PARSE`): name the unrelated clocks with `BLOCK PATH`.

Verified with the f32c SoC on the ULX3S (ECP5, VHDL: 350 registers, two PLLs, the DVI framebuffer's crossings into the pixel clock) and the Yellowstone/Liron disk controller (MachXO2: a SCUBA ROM of four `DP8KC`, registers clocked by the Apple II bus strobe).

Constructs that yosys accepts are read the same way: a `(* full_case *)` case lists the values that matter (the others are don't-cares, no latch); a parameter test around the reset if of an edge-sensitive block (`always @(posedge clk or posedge rst) if (IRQ) begin if (rst) ...`) selects its branch; an input port that its module drives on every bit (the `D_IN_0` of an `SB_IO` driving the port the instances leave open) is read as an output (`IR-INPUT-DRIVEN`, warning). Verified with ice40-playground's riscv_usb (PicoRV32 and USB on the iCEBreaker: `SB_PLL40_2F_PAD`, `SB_IO`, `SB_SPRAM256KA`, `SB_SPI`, `SB_LEDDA_IP`).

Designs built with yosys/nextpnr from a Makefile have no project file: an OpenCDC project lists the Makefile's sources and the `.lpf` (verified with a ZX Spectrum on the ULX3S). nextpnr's own constraint files are read for their clocks: in a `.pcf`, `set_frequency <net> <MHz>` (`set_io` and the other placement commands are skipped); in a `--pre-pack` script (`.py`), `ctx.addClock("<net>", <MHz>)`, other statements are counted in one `CON-NEXTPNR-IGNORED` note. Net names are Yosys' (`uart_i.sys_clk_i`, `.` between levels) and name the physical net: a net that only passes a port on is the port's clock; a net driven by a divider or a PLL model keeps the clock derived in the design (`CON-NEXTPNR-DERIVED`), as nextpnr only checks its frequency (verified with the CSI-2 receiver on the iCEBreaker). The internal oscillators (`OSCH`, `OSCG`, `SB_HFOSC`, `SB_LFOSC`, Gowin `OSC`) are clocks of their own with their nominal frequency.

SCUBA netlists (the HDL that IPexpress generates) set the parameters of their cells with `defparam` lines before the instances. When such a cell has no model and is analyzed as a black box (`unknownModules: blackbox`), the defparams of the module are read after its instances (`FE-DEFPARAM-FORWARD`), as Verilog tools read them. A clock input of a built-in model that is tied to a constant (the unused port B of a RAM used as a ROM) is reported as an unused interface (`CLK-UNUSED-INTERFACE`, info), not as `CLK-CONSTANT`.

In Quartus SDC, a net may be named with its entities (`get_nets {I2C_HDMI_Config:u_I2C_HDMI_Config|mI2C_CTRL_CLK}`; a clock created on it takes that name, as in Quartus), and a clock given as a pattern to `set_input_delay`/`set_output_delay -clock [get_clocks {*DDR3_PLL5*clk[2]}]` is the first clock (also from `derive_pll_clocks`) whose name or alias matches it. Verified with BrianHG's DDR3 controller on the DECA board (MAX 10: five DDR3 clocks and two video clocks; the PLL is told a phony input frequency on purpose, reported as `CON-INPUT-PERIOD`).

The clock outputs of the PLL models are also pins by Quartus' names in `get_pins` (`u_pll|altpll_component|auto_generated|generic_pll1~PLL_OUTPUT_COUNTER|divclk`, the `-source` of a `create_generated_clock`); `-nowarn` (Quartus' `-quiet`) is accepted by `get_clocks`; a `create_generated_clock` whose targets match nothing defines no clock (the query reports it). Quartus' `set_clock_groups -exclusive` (an old alias of `-logically_exclusive`, used to cut paths between unrelated clocks; Quartus' Timing Analyzer treats all clock groups alike) is read as `-asynchronous` (`CON-EXCLUSIVE-AS-ASYNC`), so that the crossings between the groups are checked.

#### VHDL and mixed designs

Files ending in `.vhd` or `.vhdl` are VHDL (VHDL-2008, which also accepts VHDL-93 code). A source entry can name the VHDL library the file is compiled into; the default is `work`:

```json
"sources": [
  {"file": "olo/olo_base_pkg_math.vhd", "library": "olo"},
  {"file": "olo/olo_base_cc_bits.vhd",  "library": "olo"},
  "rtl/top.v"
],
"parameters": {"Width_g": 8, "MODE": "\"FAST\""}
```

`parameters` overrides generics (VHDL) or parameters (Verilog) of the top level; values are written in the syntax of the top's language. VHDL and Verilog files can be mixed freely: Verilog can instantiate VHDL entities and VHDL can instantiate Verilog modules (as a component or with `entity work.name`), nested to any depth. Names are matched case-insensitively across the border, and port width differences follow the Verilog rule. A VHDL record port connects to a SystemVerilog packed struct (first field = most significant bits, as in both languages), and VHDL can associate fields, elements and slices of a Verilog port separately (`i.hdr.len => x`, `d(0 to 3) => y`). Black boxes are reported as `IR-UNRESOLVED-INSTANCE`.

Clocked processes as synthesis tools read them: an asynchronous reset whose clock edge is a nested `if` in the `else` branch (`if rst = '1' then ... else if rising_edge(clk) then ... end if; end if;`), as for `elsif`; an edge ANDed with enables (`if rising_edge(clk) and ce = '1' and (not C_cache or w = '0') then`); a process made only of clocked ifs (one per edge, or several on the same edge with different enables, where a later assignment still wins); a shared variable array written by several processes (a true dual-port RAM: each port writes its own copy and every read sees all of them, as for the vendor RAM models). A function that reads a file at elaboration (a ROM loaded from an SREC or hex file) stops at the first read: its result is unknown (`IR-UNSUPPORTED-INIT`).

#### Vendor primitives

The complete list, with what each model describes and which pins it ignores, is in [docs/primitives.md](docs/primitives.md).

Designs that instantiate FPGA vendor primitives directly need no simulation libraries: when a primitive is instantiated and the sources don't define it, OpenCDC adds its built-in model (reported once as `FE-PRIMITIVES`). A module of the same name in the sources always wins.

| Library | Primitives |
|---|---|
| Xilinx UNISIM | `FDRE`, `FDSE`, `FDCE`, `FDPE` and the older `FD*` forms, `LDCE`/`LDPE`, `BUFG*`, `BUFH*`, `BUFR`, `BUFIO`, `IBUF*`/`OBUF*`/`IOBUF`, `SRL16E`/`SRLC32E`, `LUT1`–`LUT6_2`, `MUXF7/8`, `VCC`/`GND`; `IDDR`/`IDDRE1`, `ODDR`/`ODDRE1`, `IDELAYE2/3`, `ODELAYE2/3`, `IDELAYCTRL` (`RDY` has no clock domain); `RAMB18E1`, `RAMB36E1`, `RAMB18E2`, `RAMB36E2` (each port in its own clock: data written by one port and read by the other is a crossing; a port whose write enable is tied off writes nothing); `ISERDESE2/3`, `OSERDESE2/3` (serial side on `CLK`, word on `CLKDIV`); `URAM288` (one clock); `BUFR` (`BUFR_DIVIDE`) and `BUFGCE_DIV` (`BUFGCE_DIVIDE`) create divided clocks with their period |
| Xilinx clocking | `MMCME2/3/4_BASE/ADV`, `PLLE2/3/4_BASE/ADV`: every `CLKOUT*` becomes a clock derived from `CLKIN1`, so its domains are synchronous to each other and follow the input clock's constraints. Each output's period is the input period × `DIVCLK_DIVIDE` × `CLKOUTn_DIVIDE[_F]` / `CLKFBOUT_MULT[_F]` (the input period comes from the input clock's constraint, or from `CLKIN1_PERIOD`), so CDC-007 can check pulses; the clock is named after the pin (`top.mmcm.CLKOUT0`). `LOCKED` has no clock domain (a reset released by it must be synchronized, CDC-006) |
| Xilinx XPM | `xpm_cdc_single`, `_array_single`, `_gray`, `_handshake`, `_pulse`, `_async_rst`, `_sync_rst`, `xpm_fifo_async` — recognized as the matching synchronizer structures; `xpm_fifo_sync` (one clock); `xpm_memory_sdpram`, `_tdpram`, `_spram`, `_dpdistram` (`CLOCKING_MODE = "independent_clock"` crosses clocks, `"common_clock"` does not) |
| Xilinx GT | `GTXE2/GTHE2/GTPE2/GTHE3/GTHE4/GTYE3/GTYE4_CHANNEL` and `_COMMON`, `IBUFDS_GTE3/4`: `RXOUTCLK`/`TXOUTCLK` are clock sources of their own (constrain them like in Vivado: `create_clock -period 3.2 [get_pins u_gt/RXOUTCLK]`), `TXDATA` is captured on `TXUSRCLK2`, `RXDATA` comes out on `RXUSRCLK2`, reset-done/lock outputs have no clock domain |
| Intel / Lattice / Gowin PLLs | `altpll` (multiply/divide), `altera_pll` (frequency strings), Lattice `EHXPLLL` (ECP5), `SB_PLL40_CORE/PAD` (iCE40), Gowin `rPLL`/`PLLVR`: outputs are derived clocks with computed periods, lock outputs have no clock domain (Verilog only) |
| Intel | `altera_std_synchronizer`, `altera_std_synchronizer_bundle`, `altera_reset_synchronizer`, `dcfifo`, `altsyncram` / `altera_syncram` (port B on `clock1` when its address or output register says so), `altddio_in`, `altddio_out` |

VHDL code reaches them through `library unisim; use unisim.vcomponents.all;`, `library xpm; use xpm.vcomponents.all;` or `library altera_mf; use altera_mf.altera_mf_components.all;`. `ASYNC_REG` on an instance (Verilog attribute or VHDL `attribute ASYNC_REG of s1 : label is "TRUE"`) marks a synchronizer stage. Parameters the models do not use are ignored, and connections to pins they do not model (cascade, ECC, ...) are listed as `FE-PRIMITIVE-PORT` information. Other unknown modules remain errors (`FE-UNKNOWN-MODULE`).

#### SystemVerilog interfaces

An interface instance becomes part of the module that declares it (its signals are named `ia.data`, its own `always` blocks and ports are analyzed there). A module with an interface port gets one port per interface member it uses (`b.data`), in the direction of the modport, or — for generic `interface` ports — in the direction of its use. Interface arrays (`bus_if b[2]`) and interface ports passed on to submodules work the same way. Project files with `.sv` sources default to SystemVerilog. Functions declared in interfaces (also through modport `import`) and modport expressions (`input .g(gray)`) work. Not modelled: clocking blocks, virtual interfaces.

#### Resolved internal nets

Internal explicitly resolved Verilog nets (`tri`, `tri0`, `tri1`, `wand`, `wor`, `triand`, `trior`) preserve the corresponding bit from every potential driver for CDC. Child `inout` input connections remain on the shared net. This conservative dependency model does not simulate drive strength, pull values, contention, or mutually exclusive enables; see [stage 94](docs/progress/stage-94.md).

#### Editing projects in the GUI

**File → New Project…**, **Edit Project…** (Ctrl+E) and **Save Project As…** open the project settings: sources in compilation order with their VHDL library, constraints (with the module a scoped constraint file is run in), waivers, IP repositories, top parameters/generics, defines, include directories and the analysis options. The project is written back as `*.ocdc.json` with paths relative to the file, and analyzed again.

Examples: `examples/vhdl/` has VHDL versions of all four examples, `examples/mixed/` has mixed versions; both give the same CDC results as the Verilog originals.

## Repository layout

```
cmake/        build helpers (warnings, dependencies, "no Qt in core" check, install/CPack)
docs/         architecture and design documents
src/core/     diagnostics, IDs, Result<T>, progress/cancellation (no Qt, no slang)
src/ir/       Design IR: SigSpec, cells, registers, module bodies, instance tree, dump
src/graph/    DesignView: cross-hierarchy driver lookup over the IR
src/constraints/ SDC/XDC subset interpreter and design object resolver
src/clock/    clock tracing, clock model, relation matrix
src/cdc/      sequential dependency graph, crossing detection, synchronizer recognition,
              advanced analysis (reset/protocol synchronizers, reconvergence)
src/rules/    rule interface, registry, CDC-001 … CDC-010 (specs: docs/rules/), waiver matching
src/schematic/ CDC schematic model, layered layout and SVG output (no Qt)
src/frontend/ IFrontend interface, language selection and mixed-language linking;
              slang adapter (the only place slang is used) with the Verilog IR builder;
              vhdl/: own VHDL parser, elaborator and IR builder
src/engine/   project files, waiver files, AnalysisSession facade, JSON / HTML / CSV reports
src/cli/      opencdc command line tool
src/gui/      opencdc-gui (Qt6 Widgets)
tests/        Catch2 unit tests, CLI end-to-end tests, headless GUI tests, install test, benchmark census
tools/bench/  benchmark design generator (gen_bench.py)
tools/ci/     verify-windows.ps1: one-step Windows build/test/package check;
              vhdl-corpus.sh: VHDL regression on pinned open-source projects (run by CI)
              sv-corpus.sh: SystemVerilog regression (PULP AXI CDC through interfaces, run by CI)
tools/vhdl/   opencdc-vhdl-parse / opencdc-vhdl-elab development tools
examples/     real Verilog test designs; vhdl/ and mixed/ versions of them
```
