# OpenCDC Analyzer

[![CI](https://github.com/silytoxic-arch/open-CDC/actions/workflows/ci.yml/badge.svg)](https://github.com/silytoxic-arch/open-CDC/actions/workflows/ci.yml)

FPGA clock-domain-crossing (CDC) static analysis tool for Verilog, VHDL and mixed designs. The **0.96.1** development version rejects malformed waivers and blocks strict CI acceptance on ignored constraint options and unverified protocols. Version 0.96.0 added an opt-in strict CDC check for CI. Version 0.95.0 added Gowin DVI TX clock-domain analysis for the Tang Nano 20K HDMI example. Version 0.94.0 added Gowin camera/FIFO/PLL coverage, Intel Native PHY RX domains and conservative resolved-net dependencies. Validation evidence and model limits are recorded in the [release checklist](docs/release-checklist.md), [0.96.1 verification](docs/progress/stage-96.1.md), [stage 95 report](docs/progress/stage-95.md) and [development plan](docs/development-plan.md).

The architecture is described in [docs/architecture.md](docs/architecture.md).

## What works today (stages 1–91)

| Feature | Status |
|---|---|
| OpenCDC project loading and validation (`*.ocdc.json` and macOS `*.ocdc`) | ✅ |
| Quartus projects (`.qpf`, `.qsf`): analyzed directly or imported (`opencdc import`): the revision's settings evaluated as Quartus does (sourced scripts, IP file lists `.qip` with `$::quartus(qip_path)`, Platform Designer systems by their generated `.qip`), design files with their VHDL libraries, include directories, macros, top parameters, SystemVerilog mode, SDC files; what is not read is reported. Constructs that are errors in (System)Verilog but that Quartus accepts are read as Quartus does, with a warning each: nets assigned in procedural blocks, names of a generate block used in its module, `always` blocks without an event control (combinational, as synthesis tools read them). Verified with the MiSTer framework (Template_MiSTer: Cyclone V with its HPS, three PLLs, 414 crossings) and a whole core on it (NES_MiSTer: SystemVerilog and VHDL, 457 instances, 3754 registers, 523 crossings) | ✅ |
| FuseSoC cores (`.core`, CAPI2): analyzed directly or imported: a target (`--target`, default `synth`, else `default`) with its filesets and their conditions (`tool_vivado ? (...)`), the dependency cores found below the core's directory (first), include files, `xdc`/`sdc` constraints, `vlogdefine`/`vlogparam`/`generic` parameters, `SYNTHESIS` defined for synthesis tools; lowRISC's `primgen` and the `icepll` generator written by OpenCDC, other generators reported. Verified with the lowRISC ibex demo system (Arty A7) and SERV's servant SoC on boards of every vendor | ✅ |
| Lattice Diamond projects (`.ldf`): analyzed directly or imported: the default implementation's design files, IPexpress modules by their generated HDL, preference files (`.lpf`: `FREQUENCY`/`PERIOD` clocks, `BLOCK PATH` between clock nets) and Synplify constraints, the top. Verified with the f32c SoC (ULX3S, ECP5) | ✅ |
| Gowin EDA projects (`.gprj`): analyzed directly or imported: the enabled design and SDC files, the top module, Verilog standard and include directories of the synthesis settings (`impl/*process_config.json`); without a top module, the root with the deepest hierarchy; Gowin cells (`CLKDIV`, `OSER4/8/10`, `IDES4/8/10`, LVDS buffers) modelled in Gowin projects. Verified with NESTang/RGB LCD/HDMI (Tang Nano 20K), PicoTiny (Tang Nano 9K) and OV5640 DVP/RGB (Tang Mega 138K) | ✅ |
| Vivado projects (`.xpr`): analyzed directly (CLI, GUI) or imported into an OpenCDC project (`opencdc import`): the sources, IP and block designs, VHDL libraries, Verilog headers, defines, generics, top and constraints (with their module scopes) of the current synthesis run; disabled, simulation-only, missing and unreadable files reported. Verified with the Vivado projects of ArtyS7-RPU-SoC, the Loongson chiplab SoC, the Fuxi SoC and five Zynq-7000 block design projects (same results as their hand-written projects) | ✅ |
| Verilog-2001/2005 parsing, preprocessing (`include/`define/`ifdef), elaboration (parameters, generate, instance arrays) via slang | ✅ |
| SystemVerilog interfaces: interface instances (with their own logic), modport/generic interface ports, interface arrays, ports passed down the hierarchy; verified on PULP `axi_cdc_intf` | ✅ |
| VHDL-93/2008 (own frontend): libraries and packages (`std`, `ieee` incl. `numeric_std`, `std_logic_arith`, `math_real`), generics, records, arrays and memories, functions/procedures, generate/block, component and entity instantiation, clocked processes in all common styles. Verified on open-logic, neorv32, PoC, OSVVM, surf and the microwatt POWER SoC (ECP5 and Arty A7 builds, the latter with the LiteX-generated LiteDRAM/LiteEth/LiteSDCard cores) | ✅ |
| Mixed Verilog/VHDL designs in both directions, with parameters/generics and ports converted across the border; VHDL records ↔ SystemVerilog packed structs, and VHDL element associations (`p.f`, `p(i)`, `p(h downto l)`) on Verilog ports and packed fields, including nested indices into fixed-size arrays, static VHDL ranges, and zero-width associations | ✅ |
| Built-in models of vendor primitives, used when the design instantiates them without a definition: Xilinx UNISIM flip-flops/latches/buffers/SRLs/LUTs/block RAM/DDR/I-O delays/DSP48 slices, BSCANE2 (JTAG clock), XPM CDC macros, `xpm_fifo_async`, `xpm_fifo_sync` and XPM memories, MMCM/PLL clock generators (also Spartan-6 `PLL_BASE`/`PLL_ADV` and Spartan-3/6 `DCM_SP`/`DCM_CLKGEN`; outputs become clocks derived from the input clock, with periods from the multiply/divide parameters), GT transceivers (recovered/transmit clocks as clock sources of their own), Intel `altera_std_synchronizer`/`dcfifo`/`altsyncram`/`altddio`/`altpll`/`altera_pll`, the Cyclone IV E / 10 LP PLL atoms and the MAX 10 I/O atoms of `altera_gpio_lite`, Lattice ECP5/iCE40 PLLs, block RAMs and DDR cells, Gowin PLLs and block RAMs, Microchip PolarFire PLLs and clock buffers, Cologne Chip GateMate PLLs; also from VHDL via `unisim.vcomponents`, `xpm.vcomponents`, `altera_mf.altera_mf_components`, the Lattice (`ecp5u`, iCE40) and Gowin (`gw1n`, `gw2a`, …) `components` packages, or a locally declared component | ✅ |
| Module list and elaborated instance hierarchy | ✅ |
| Frontend diagnostics with file/line, including unsupported or erroneous code | ✅ |
| CLI `opencdc analyze`, with a JSON result | ✅ |
| Qt6 GUI: project explorer, design hierarchy, messages, source viewer with jump-to-source, run report; new/edit/save-as project (sources and their VHDL library, constraints, waivers, parameters, defines, include directories, options) | ✅ |
| RTL extraction into a word-level Design IR: registers with clock, async resets, sync reset (also written as a comparison, `if (rstn == 1'b0)`) and enable; latches; combinational cells; memories; instance tree | ✅ |
| `opencdc analyze --dump-ir`, and a JSON register list | ✅ |
| SDC/XDC subset: `create_clock`, `create_generated_clock`, `set_clock_groups`, `get_ports`/`get_pins`/`get_nets`/`get_clocks` (globs, bit selects, Vivado flip-flop pins by name `<reg>_reg/Q`, `C`, `D`, `CE`, `R`, `S`, `CLR`, `PRE` (e.g. ADI's `get_pins -hier *rst_sync_reg/PRE`), `get_clocks -of_objects [get_nets …]` in clock groups and `set_input_delay -clock`, clock-level `set_false_path` / `set_max_delay -datapath_only` (`-from [get_clocks a] -to [get_clocks b]`), abbreviated options such as `-of`) | ✅ |
| On macOS, Vivado `get_nets -regexp` matches complete net names and individual packed-vector bits. With `-hierarchical`, it searches full names inside the current instance's subtree. The collection can be used for clock targets and `set_false_path -through`. | ✅ |
| On macOS, Vivado `get_nets -filter` selects scalar nets and packed-vector bits by their full `NAME` and by HDL attributes on signals marked `DONT_TOUCH` or `KEEP`. It supports glob or Tcl regular-expression comparisons. Hierarchical searches stay inside the current instance's subtree. | ✅ |
| On macOS, the Max-delay limits report includes Vivado XDC declarations that account for clock skew, with the selected scope, limit, and source location. These declarations retain the normal CDC analysis of the selected crossings. | ✅ |
| On macOS, the Delay limits table and JSON and HTML reports show Vivado XDC `set_min_delay` declarations with supported `-from` and `-to` collections, including signed limits and source locations. The declared limits remain visible during clock-group review. | ✅ |
| On macOS, Vivado XDC reports include the 7-series AXI Quad SPI v3.2 configuration-clock limits. The documented launch pin resolves to the model's SPI clock register, and a datapath-only maximum to `STARTUPE2/USRCCLKO` appears as a configuration-clock limit. | ✅ |
| On macOS, Vivado XDC `set_multicycle_path` reports cycle counts, setup and hold reference edges, ordered selectors, confirmed clocks, and source locations. These declarations appear in JSON and HTML. The analyzer retains the normal CDC classification. | ✅ |
| On macOS, Vivado queries can use the names of Verilog escaped identifiers without the lexical delimiters. Cell, pin, and net selections retain the original elaborated objects for timing and CDC analysis. | ✅ |
| On macOS, imported 7-series MIG netlists can resolve PHASER input and output pin constraints. The interface model flags unverified PHY behavior in Strict CDC. | ✅ |
| On macOS, maximum delay declarations to connected `PHY_CONTROL/RESET` pins appear in timing reports. Strict CDC retains PHY behavior for review. | ✅ |
| The macOS build traces `ISERDESE2` parallel data in MIG `MEMORY_DDR3` mode to the `CLKDIVP` clock. PHASER clock timing remains subject to Strict CDC review. | ✅ |
| The macOS build traces 7-series MIG read data through `IOBUF_DCIEN` and `IDELAYE2_FINEDELAY` to its board pin or configured fabric input. Strict CDC retains calibration and termination for review. | ✅ |
| The macOS build traces the complementary `IOBUFDS_DIFF_OUT_DCIEN` outputs through the DQS receive pair and local transmit loopback. Strict CDC retains PHY timing for review. | ✅ |
| The macOS build assigns independent-clock MIG `IN_FIFO` and `OUT_FIFO` data and status to the documented read and write clock domains. Strict CDC retains FIFO internals for review. | ✅ |
| The macOS build identifies MIG `PHASER_REF` lock status at the actual primitive pin in reset and CDC reports. Strict CDC retains lock timing for review. | ✅ |
| The macOS build applies the 7-series `ODDR` input pulldowns to open reset and set pins while tracing driven control crossings. | ✅ |
| On macOS, Vivado `get_pins -regexp` uses Tcl regular expressions for modeled instance pins and individual register pins. It supports case-insensitive name queries, matching inside the current instance, and regular expressions in supported filter properties. The collection retains each pin's owning register and bit for timing exceptions. | ✅ |
| On macOS, Vivado `get_cells` and `get_pins` can also match a VHDL generate or block prefix for registers written inside that scope. The resolver derives the alias from the elaborated process and keeps the original HDL signal and bit in the analysis results. | ✅ |
| On macOS, Vivado `set_false_path -through` accepts nets, hierarchical pins and modeled register input or Q pins. A register input matches its owning register, pin role and bit. Objects in one collection are alternatives. Repeated options are matched in order, with any applicable startpoint, endpoint and setup or hold qualifiers. The analyzer requires all branches of a reported dependency to be covered before marking it as constrained. | ✅ |
| Register-level timing exceptions: `set_false_path` and `set_max_delay -datapath_only` between registers, pins, ports and clocks, with one side alone (`-to` reset pins) or mixed (`-from <clock> -to <registers>`); a crossing they cover whose clock relation is unknown is analyzed as asynchronous, with the constraint named; in Quartus constraints, plain names (`set_false_path -from {cfg[*]}`) are keeper collections. A crossing of a known clock relation that an exception covers keeps its verdict and shows the exception (declared quasi-static by the designer); the CLI counts them | ✅ |
| Vendor Tcl constraint scripts: `foreach`, `if`/`elseif`/`else`, `for`, `while`, `expr`, `llength`/`lindex`/`lappend`/`incr`, `get_property` (clock `PERIOD`, cell properties); `get_cells` returns flip-flops and instances, with `-hierarchical`, `-regexp` and `-filter` (`NAME`, `PARENT`, `REF_NAME`, `ORIG_REF_NAME`, `IS_SEQUENTIAL`, HDL attributes such as `ASYNC_REG`); netlist traversal with `get_pins`/`get_nets`/`get_cells -of_objects` (flip-flop pins `C D Q CE CLR PRE R S`, `REF_PIN_NAME`, `DIRECTION`, `IS_LEAF`, `IS_PRESET`, …). Verified with the constraint scripts shipped with alexforencich's verilog-ethernet (`axis_async_fifo.tcl`, `sync_reset.tcl`, `eth_mac_fifo.tcl`, `mii_phy_if.tcl`) | ✅ |
| Tcl procedures (`proc` with default and `args` parameters, `return`, `global`) and `source` (relative to the sourcing file, then the project's `tclSourceDirs`); all constraint files of an analysis share one interpreter, as in Vivado and Quartus | ✅ |
| On macOS, Tcl `switch` selects a constraint body using exact, glob, or regular-expression matching. The analyzer supports grouped and separate arms, default arms, shared bodies, and regular-expression capture variables. An unresolved selector is reported and stops the active script. | ✅ |
| Quartus SDC: `get_registers`/`get_keepers`/`get_nodes` and `get_cells`/`get_pins` with `|`-separated names (registers named after their HDL signal), `get_collection_size`, `foreach_in_collection`, `get_node_info -name`; pin paths into IP internals (`pll|auto_generated|pll1|clk[0]`) resolved to the IP's port; periods with units (`"40.000 ns"`, `{125 MHz}`); `derive_pll_clocks`; register-to-register `set_max_delay` and `-from *`. Verified with the Quartus scripts of verilog-ethernet's DE2-115 example; full names with `entity:instance` levels (`*altera_std_synchronizer:*|din_s1`) | ✅ |
| Source-synchronous inputs: OpenCDC applies the virtual input clock convention when the same-period capture dependencies resolve to a single verified clock family (`CDC-SOURCE-SYNC`). Ambiguous matches remain visible for review. | ✅ |
| Scoped constraints (Vivado `read_xdc -ref <module>` / `SCOPED_TO_REF`): a constraint file run once in every instance of a module, with names relative to the instance and `get_ports` naming the instance's ports — as IP libraries ship them (open-logic, hdl-modules). From a script (`read_xdc -ref`, also `-cells`) or in the project (`{"file": "x.tcl", "ref": "module"}`). Abbreviated queries (`get_cell`, `get_pin`, …) are accepted, as in Vivado | ✅ |
| `current_instance` (names relative to an instance; `..`; reset by `current_instance` without an instance and at the end of each file; `get_ports` keeps naming the top-level ports, `get_ports -scoped_to_current_instance` the instance's pins), `get_ports -of_objects <nets>`. Flip-flop cells and pins are one per bit, named as Vivado names them (`x_reg[3]`, also `x_reg[0]` for a one-bit vector), also for `-filter {NAME =~ …}`. A port of an unpacked array type is one port per element, as in Vivado (`sfp_led[0]` for `output logic sfp_led[2]`, `sfp_rs[1][0]` for a bit of `output logic [1:0] sfp_rs[4]`) | ✅ |
| Output ports: an output timed against a clock (`set_output_delay -clock`) must be driven by registers (or inputs) of a clock synchronous to it; a driver of an asynchronous or unrelated clock is reported as `CDC-OUTPUT-CLOCK`. Forwarded clocks (`create_generated_clock` on the output port) and virtual clocks of the driver's period are synchronous; `set_false_path -to` the port exempts it | ✅ |
| Suggested constraints (`--suggest-sdc`, GUI *Export Suggested Constraints*, HTML report section): `create_clock` for clock inputs and GT/black-box clock pins without a constraint, `create_generated_clock` for fabric dividers, `set_clock_groups` for clock families with unknown relations in both directions, keeping existing clock relationships and modeled max-delay scopes intact. Suggested names are unique and clock group selectors match names literally. Review the TODO and VERIFY annotations | ✅ |
| Constraint consistency checks: a generator configured for another input period (`CON-INPUT-PERIOD`), a constraint on a generator output that disagrees with the generator (`CON-PERIOD-MISMATCH`), overlapping clock groups or related clocks declared asynchronous (`CON-GROUP-*`); a single `-group` makes its clocks asynchronous to all others, as in SDC | ✅ |
| Vivado clock report cross-check (`--vivado-clocks`, project field `vivadoClockReports`, GUI project editor): `report_clocks` / `report_timing_summary` output read back, clocks matched by source pin or name, period mismatches (`VIV-PERIOD-MISMATCH`) and clocks only one side knows reported | ✅ |
| A clock declared on an ordinary single-edge register output is flagged when its period is shorter than two verified capture periods. The report retains the declared period. Missing or conflicting capture timing leaves the period unverified for clock relationships, Tcl timing queries, and CDC checks. | ✅ |
| Clock domain analysis: register clock tracing through hierarchy, inverters, gating, clock muxes, dividers; clock relation matrix (same / synchronous / asynchronous / exclusive / **unknown**, with a reason for each direction) | ✅ |
| GUI Clock Domain Viewer (frequency, derived clocks under their master, period derivation such as `clk_in × 0.5`), JSON `clockAnalysis` section | ✅ |
| Sequential dependency graph: register inputs traced back through logic and hierarchy | ✅ |
| CDC path search between asynchronous / unknown-relation clocks; single-bit / multi-bit; control / data; full hierarchical path | ✅ |
| Synchronizer recognition: 1/2/3/N-flop chains (including vector shift registers and chains across modules) with checked conditions; data qualified by a synchronized enable/select, also when the source data is decoded into the enable, selects the qualifier, or is ANDed with it (`q <= req_sync & f(src)`, `q <= req_sync ? f(src) : 0`). Results are reported in three levels: structure recognized, necessary conditions verified, protocol conditions unverified | ✅ |
| Protocol synchronizers: toggle (pulse), Gray code (encoder and ±1 step proven), request/acknowledge handshake, asynchronous FIFO (memory + Gray pointers in both directions, or a write pointer committed through a handshake as in frame FIFOs), reset synchronizers; grouped into synchronizer structures (all crossings of one FIFO instance form one structure, and reconvergence among its pointers, requests and acknowledges is part of its protocol) | ✅ |
| Sources in any common encoding: UTF-8, UTF-16 with BOM, GB18030/GBK (Chinese comments of Windows editors), Windows-1252; converted to UTF-8 for analysis and the source viewer (`FE-ENCODING` note) | ✅ |
| Vivado IP from its configuration file (`.xci` in the sources, XML and JSON formats, and `.xcix` core containers): FIFO Generator (native and AXI-Stream, common or independent clocks: an asynchronous FIFO with Gray pointers and reset synchronizers), AXI4-Stream Data FIFO, Clocking Wizard (output clocks derived from the input, with Vivado's clock names `clk_out1_clk_wiz_0` and its MMCM/PLL pins `<instance>/inst/mmcm_adv_inst/CLKOUT0` (`plle2_adv_inst`) usable in constraints), Block Memory Generator (native RAMs retain write and read clocks and map asymmetric data lanes), one-clock datapath IP (CORDIC, floating point, ...), the 7-series DDR2/DDR3 memory interface (MIG: `ui_clk` derived from the system clock, named `clk_pll_i` as in Vivado; every user interface port in `ui_clk`), XADC Wizard, the UltraScale GTH/GTY Transceivers Wizard (user clocks of their own with Vivado-compatible `get_clocks -of_objects`, ports in their TX/RX user clock, DRP or free-running clock domain), the 7-series GTP/GTX/GTH Transceivers Wizard, the 10G/25G Ethernet PCS/PMA (`ten_gig_eth_pcs_pma`) the 10G/25G Ethernet subsystem as PCS/PMA (`xxv_ethernet`), the 1G/2.5G Ethernet PCS/PMA or SGMII (`gig_ethernet_pcs_pma`: transceiver, or SGMII over UltraScale LVDS with clocks derived from the reference), XAUI (`xaui`), 100G Ethernet CAUI-4 (`cmac_usplus`), the Clause 74 FEC (`ieee802d3_clause74_fec`), AXI DMA in direct register mode (`axi_dma`), AXI Clock Converter, AXI Crossbar (ports from the configuration for Verilog designs) and AXI Interconnect, the Block Memory Generator with an AXI4 interface, AXI GPIO/IIC/Timer/UART/Quad SPI (also with the AXI4 memory interface and the STARTUP primitive), block design Slice/Concat/Constant, Processor System Reset, Utility Vector Logic, AXI protocol/width/clock converters, data FIFOs and register slices, AXI BRAM Controller, AXI APB Bridge, AXI Interrupt Controller, AXI Ethernet Lite, the Zynq-7000 Processing System (fabric clocks named `clk_fpga_n` as in Vivado), the Zynq UltraScale+ MPSoC (PL clocks named `clk_pl_n`), SmartConnect, ILA, System ILA and VIO debug cores; Vivado block designs (`.bd`, JSON and the XML format of Vivado 2018.2 and earlier: the modules Vivado generates with its instance paths, interface nets expanded through the cells' port maps, the IP cells modelled from their configurations); ports from the IP's component file next to an XML `.xci` or from a VHDL component declaration of the IP; other IP (your own, a board vendor's) from its IP repository (`ipRepositories`: its `component.xml` and HDL) or from its output products (the generated HDL in `synth/` and `ipshared/`, or the simulation netlist; encrypted files are not used), or else by the clocks of its interfaces (`ASSOCIATED_BUSIF`, a warning: crossings inside such an IP are not analyzed) (see [docs/vivado-ip.md](docs/vivado-ip.md)). Verified with the 13 FIFO configurations of Digilent's vivado-library, two Digilent IP cores, five Pmod IP block designs and five Digilent board demos (Cmod A7, Nexys A7, and the XADC demos of Arty A7, Basys 3, Zybo Z7), and the 30 Transceivers Wizard configurations of SLAC's SURF library with the PGPv3 core and the PGPv3/PGPv2fc transceiver wrappers, and SURF's PGPv3 GTX/GTP wrappers with the 7-series wizard, and SURF's 10G Ethernet (MAC + PCS/PMA) on GTX/GTH 7 series, GTH UltraScale and GTH/GTY UltraScale+, SURF's 1G Ethernet on GTP7 and UltraScale LVDS, SURF's XAUI on GTH UltraScale and GTH/GTY UltraScale+, SURF's 100G CAUI-4 wrapper, SURF's PGPv4 GTY wrapper with the Clause 74 FEC, Digilent's usb2device with the AXI DMA, the Loongson NSCSCC AXI SoC with NonTrivialMIPS (AXI clock converter, crossbars, AXI block RAM, floating point IP), the Loongson chiplab SoC with open-la500 (AXI interconnect, MIG DDR3 over AXI, `.xcix` containers), the Fuxi block design SoC, six Zynq-7000 block designs, an Ultra96 MPSoC design, a MicroBlaze camera design on Spartan-7 and a Sobel video filter on the Zybo Z7 | ✅ |
| Modules defined nowhere (vendor IP cores without their HDL): black boxes with instance and boundary coverage details, or an error with project option `"unknownModules": "error"` | ✅ |
| Every instance without a definition or built-in model is reported (`FE-UNRESOLVED-INSTANCE`), never silently a black box; a user module whose name differs from a vendor primitive only in case does not hide the primitive's model | ✅ |
| Asynchronous reset crossings (grouped per reset source and clock), reconvergence (bit-level, configurable depth), multi-bit incoherency, pulse loss (with clock periods), multi-domain logic | ✅ |
| Rules CDC-001 … CDC-010, all ten (specs in [docs/rules](docs/rules)) | ✅ |
| Tutorial [docs/tutorial-waivers.md](docs/tutorial-waivers.md): from a finding to a waiver that CI keeps checking; its commands and outputs are run as a test (`cli.waiver_tutorial`) | ✅ |
| Waiver audit for CI: `opencdc waivers <project> [--fail-on unused,expiring,expired,invalid] [--json …]` lists waiver states and use counts from a successful analysis. It exits 1 on analysis errors and 4 on the selected waiver states | ✅ |
| Waiver expiry warnings: waivers that expire within `options.waiverExpiryWarningDays` (default 30) are reported (`WAIVER-EXPIRING`), also in the JSON (`expiresInDays`), the HTML report and the GUI | ✅ |
| Waivers written for you: **Waive...** in the GUI (rule violation or output crossing) or `opencdc waive <project> --fingerprint … --rule … --reason …`; by rule and path fingerprint, into the project's waiver file (created and added to the project when there is none). GUI Waivers view: state (active / unused / expiring / expired), uses, edit and remove (`opencdc waive --remove <id>`) | ✅ |
| GUI CDC Path Viewer, Rule Violation Viewer and Output Ports viewer (outputs driven asynchronously to their `set_output_delay` clock, waived or not; example `examples/output_ports`) with filters, details (structure, reconvergence, grouped registers), fix suggestions and jump-to-source | ✅ |
| CDC schematic: launch and capture clocks, the selected path's status and synchronizer evidence, and the surrounding logic and related paths. The selected route is emphasized in the desktop view and SVG. Zoom, fit to view, PNG/SVG export, and double-click to source are available. | ✅ |
| View linkage: path/violation selection drives the schematic; hierarchy tree with CDC path and issue counts per instance and an instance filter for the path table | ✅ |
| `opencdc analyze --schematic-dir <dir>`: one SVG schematic per path (no Qt needed) | ✅ |
| Waivers: by rule, path fingerprint, source/destination glob; reason required, optional expiry; waived hits stay visible everywhere ([docs/waivers.md](docs/waivers.md)) | ✅ |
| Crossings summarized by directed clock pair and path relation (paths, synchronized, violations, risk, review) in the CLI, the GUI run report, the HTML report and the JSON result (`clockPairs`) | ✅ |
| Reports: self-contained HTML (summary, stages, clocks, rules, every path with its schematic, structures, waivers with their state (active, expiring, unused, expired), diagnostics, unanalyzed constructs), CSV (paths, rule hits, waivers with their state, output crossings), JSON (streamed) — from the CLI and the GUI | ✅ |
| Scale: generated 1.02M-register SoC with 177,745 CDC paths, CLI median 8.82 s / 2.80 GB peak RSS on Apple M4 macOS arm64 Release; GUI tables are model/view ([measurement details](docs/benchmarks.md)) | ✅ |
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

With parallel CTest, macOS runs one OpenCDC desktop test at a time, including the installed-app smoke test. Core and CLI tests can run alongside them.

For local Apple Silicon packaging, Qt 6.10.3 includes a startup fix for environments that restrict CPU feature queries. Set `OPENCDC_QT_PREFIX` to use that SDK with `tools/macos/build-macos.sh`. Open the packaged `OpenCDC.app` in Finder or with `open -a /path/to/OpenCDC.app`.

For a Finder-ready local development build, run `cmake --build --preset macos-release --target opencdc-macos-app`. Open `build/macos/local-macos/Release/OpenCDC.app`. This target bundles Cocoa and the Qt frameworks and signs the app locally. It can also be built with `cmake --build <build-dir> --config Release --target opencdc-macos-app`.

From a macOS desktop session, use `cmake --build --preset macos-release --target opencdc-macos-app-checked` to verify the staged app's launch and exit before publishing it at the same path. A failed check leaves the last published app in place. Set `OPENCDC_MACOS_STAGING_ROOT` to an existing scratch directory on another volume to place deployment and launch-check temporary files there. The final app is published on the output volume.

When disk space is tight, an existing `macos` build can put executables, test output and app staging on a writable scratch volume. Keep it mounted throughout the build and checks.

```sh
(
    scratch="/path/to/writable/scratch"
    mkdir -p "$scratch/tmp"
    export TMPDIR="$scratch/tmp"
    cmake --preset macos -DOPENCDC_MACOS_SCRATCH_DIR="$scratch"
    cmake --build --preset macos-release --parallel 2
    ctest --preset macos-release --parallel 1 --output-on-failure --no-tests=error
    cmake --build --preset macos-release --target opencdc-macos-app-checked
    cmake --preset macos -DOPENCDC_MACOS_SCRATCH_DIR=
)
```

Each build tree uses its own subdirectory on the scratch volume. CMake metadata, object files, libraries and the published `OpenCDC.app` stay in the build tree. `OPENCDC_MACOS_STAGING_ROOT` still takes precedence for app staging when set. Clear the CMake option before disconnecting a temporary volume if you plan to return to the usual build paths.

To check a signed bundle in a macOS desktop session, run `bash tools/macos/check-app-launch.sh /path/to/OpenCDC.app`. The check opens one instance, verifies that its main window stays visible, and quits that instance. It skips the launch if OpenCDC is already running.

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

On macOS, open the DMG and drag `OpenCDC.app` onto the `Applications` shortcut. The CLI is in `bin/` on the image. The TGZ places the same files inside a versioned directory.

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

JSON export writes clock relations, diagnostics, the design hierarchy, register list, CDC paths and synchronizer structures incrementally. On macOS, the CLI and desktop stream HTML reports to disk, and CSV export writes the reports in batches of rows. The CSV set also includes `skipped_connections.csv` (all dependencies skipped for missing clock domains, with clocks, locations and driver evidence) and `unknown_module_boundaries.csv` (all visible unknown-module connections, explicitly marked as internally unchecked). These files cover the full analysis, independent of GUI search filters or HTML preview limits. Skipped register dependencies retain the destination capture clock and edge even when their source has no clock domain. See the [coverage CSV fields](docs/progress/stage-macos-coverage-csv.md). Run `opencdc recover-csv report/` or choose **File → Recover CSV Export…** to recover an interrupted CSV export from its output directory. Recovery works without opening the original project and leaves the reports ready for inspection.

The CLI and desktop report show the number of unknown module types, their instantiated copies, and ports connected to design signals. In the HTML report, expand **Instances by module type** to see how often each missing definition is used. The counts cover the whole design, including instances beyond the 500-row boundary preview. An instance with no connected design signal contributes one instance and zero connected ports.
For exports recorded with directory identity, select the folder at its new location after a rename, a move on the same volume, or a remount of the original volume.

`opencdc analyze --quiet` summarizes the clock relation list and groups repeated `CLK-RELATION-UNKNOWN` diagnostics into a count. It keeps the clock inventory, other diagnostics and Strict CDC verdict. The default terminal output and the JSON and HTML exports include the relation details.

The CLI checks report destinations before writing. A report that would overwrite
a known analysis input or share a destination with another requested report causes
exit code 2. On macOS, the check uses the destination volume's case and Unicode
name rules for new paths. Use a separate destination for suggested constraints and waiver audit JSON.

An output directory or report write failure also returns exit code 2. The CLI
identifies the failed path and confirms exports after the files close successfully.
On macOS, ordinary report files are replaced only after a complete write in the
destination directory. Pipes and files with multiple hard links are written directly.
On macOS, project manifests and waiver edits also publish after a complete write.
Concurrent OpenCDC edits to the same waiver file apply one at a time.
When attaching a waiver file, OpenCDC stages both files and rolls back the waiver
change if publication of the project manifest fails.
After an interrupted attachment on macOS, reopening the project checks the local
journal and completes the manifest or discards an unpublished update.
Journals with filesystem UUIDs also support reopening after the original volumes
are mounted again at their original paths.
On macOS, manifest saves refuse to overwrite a pending attachment. The desktop
also checks the opened revision before saving back to the same file.

What the examples give (from the repository root; these blocks are run by the test suite, `cli.readme`, so they stay true — `...` stands for lines or parts of lines left out):

```console
$ opencdc analyze examples/smoke/smoke.ocdc.json -q
...
Clocks  : 2 (15/15 registers resolved)
...
CDC     : 7 crossing path(s), 6 synchronized, 1 unsynchronized, 6 synchronizer structure(s)
Rules   : 0 error violation(s), 0 warning violation(s), 1 path(s) at potential risk, 5 path(s) need review
  clk_a -> clk_b (asynchronous): 6 path(s), 6 synchronized, 5 need review
```

A waiver clears the reviewed hit from the violation count. Independent protocol conditions remain in review. Exit code 3 means error violations remain. Terminal path labels and review totals include unverified protocol conditions. JSON and CSV keep the original rule status; inspect the synchronizer status and unverified conditions alongside it.

```console
$ opencdc analyze examples/cdc_advanced/cdc_advanced_waived.ocdc.json -q
...
  [completed] Waiver application ... - 2 waiver(s) from 1 file(s); 3 rule hit(s) waived, 0 expired, 0 unused
...
Rules   : 3 error violation(s), 0 warning violation(s), 1 path(s) at potential risk, 4 path(s) need review, 3 hit(s) waived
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

The check rejects analysis warnings and incomplete stages, missing clocks or CDC results, unsupported RTL, unresolved register clocks, omitted primitive connections or parameters, unmatched constraint targets, unknown or unsupported constraint options, assumed clock relations, excluded connections or sources, combinational loops, and unresolved CDC findings. Active waivers still apply to the rule hits they cover. Unknown clock relations, analysis coverage gaps and unverified protocol conditions remain independent blockers. A path exception with `-quiet` can log an ignored option as informational. Strict CDC reports it under `ignored-constraint-options`. Strict CDC reports executed `set_case_analysis`, `set_clock_sense`, and `set_disable_timing` commands under `unmodeled-clock-constraints`. The diagnostic identifies the source line and any instance scope. Suggested SDC leaves generated clocks and clock groups for manual review when these propagation effects are unverified. It also blocks paths with unverified protocol conditions, such as qualified data with unchecked source stability, under `unverified-protocol-paths`. Review the path’s `unverifiedConditions` in the JSON report.

Strict policy version 13 applies clock-level `set_false_path` and `set_max_delay -datapath_only` from the launch clock to the capture clock. A clock group applies in both directions. In `clockAnalysis.relations`, `relation` and `reason` describe `a → b`. When the reverse direction has a different relation or reason, `reverseRelation` and `reverseReason` describe `b → a`.

`get_clocks -include_generated_clocks` includes the selected clocks and their generated descendants in clock groups and timing exceptions. An I/O delay reference must still resolve to exactly one clock after expansion. Clock groups resolve filter membership across each complete group. A clock selected independently by another query in the same group is confirmed. A filter with only unresolved candidates is reported as uncertain. Timing exceptions apply to confirmed clock members. For top-level port endpoints, `-from` accepts input or bidirectional ports, and `-to` accepts output or bidirectional ports. A port selected in the wrong direction is reported and omitted from the exception. Register clock and Q pins can select launch bits. Data and control input pins retain their destination roles, and an incompatible pin role is reported and omitted. An instance pin used with `-from` covers only dependencies that pass through that pin. A crossing remains visible when another branch from the same source bypasses the selected pins. If filter membership remains unknown for another candidate, Strict CDC reports the candidate and the timing exception's source location.

`create_generated_clock` requires exactly one master. A source carrying several clocks requires an explicit `-master_clock`, and the selected clock must reach the source when both options are given. Clock names and `get_clocks -of_objects` are supported as master selectors.

`create_clock` validates the entire period and waveform before applying the declaration. An explicit waveform must contain complete, ordered rising/falling pairs. It can wrap across the period boundary. A malformed declaration leaves earlier valid clocks in place and blocks Strict CDC.

`create_generated_clock -edges` derives the period and waveform from the selected master transitions. Optional `-edge_shift` values shift the individual transitions. Invalid edge timing blocks Strict CDC. When a modeled clock lacks a waveform, the analyzer identifies use of a nominal phase and duty cycle.

For numeric generated clocks, `-duty_cycle` sets the high-time percentage of the new period relative to the master's first rising edge. `-invert` inverts a known generated waveform. OpenCDC can also inherit the waveform for a 1:1 clock and derive it for a simple divide-by-two clock. Strict CDC flags invalid duty cycles and waveform requests that cannot be resolved.

In Quartus SDC, the generated waveform is relative to the selected master at the `-source` pin. OpenCDC accounts for the polarity at that pin. A master that reaches the source in both polarities blocks Strict CDC and leaves edge-derived timing unresolved.

Quartus `-phase` shifts the generated waveform by an angle measured against the generated period. `-offset` adds a signed time shift. Clock timing literals without a suffix follow `set_time_format -unit`. Downstream generated clocks use the shifted edges. Strict CDC reports a requested shift if the base waveform is unavailable.

Quartus `get_clock_info` can read the period, waveform, duty cycle, name or type of one declared clock. Periods and waveform times use the active `set_time_format` unit. If a clock or its requested timing is unavailable during Tcl evaluation, Strict CDC reports the query.

Quartus Tcl collection commands count and iterate the declared clocks selected by `get_clocks`. Stored collections retain their members, and each iteration supplies an individual clock. Timing constraints resolve pending selectors against the completed clock model. A named `get_clocks` query can discover clocks inferred from the design and only considers SDC declarations available when it ran.

The policy checks output clock exceptions against the active setup and hold checks. A clock-pair exception that cuts every active check keeps an otherwise unverified output crossing visible as asynchronous. For structurally related clocks, a setup-only or hold-only DDR phase exclusion preserves the synchronous relationship when another launch phase retains the active check. A false path with an explicitly named source endpoint can exempt that source when its destination port or reference clock matches, or when its destination is unrestricted.

`unreferenced-port-delays` covers I/O delay declarations with neither `-clock` nor `-reference_pin` when a target bit lacks an endpoint false path for any applicable timing check. With XDC semantics, a maximum delay needs setup coverage and a minimum delay needs hold coverage. Quartus reuses a single bound for both checks. The blocker includes commands given `-quiet`. A complete exception covers setup and hold for the input port as the source or the output port as the destination, with the other endpoint unrestricted.

`unverified-output-connections` identifies drivers with no source clock domain for an output bit covered by an effective `set_output_delay`. Each entry includes the source, output bit, reference clock and edge, constraint location, and remaining `unverifiedChecks`. A false path can exclude the setup check for `-max` or the hold check for `-min` on the covered bits. When a Quartus output reference has only one delay type, its value also supplies the other check. A launch-edge restriction requires a known source clock.

The policy also reports unverified dependencies into latches. Latch data and hold logic form a single value input, and the latch's own hold feedback is excluded. Clocked sources appear under `excluded-destinations`. Sources with no clock domain appear under `excluded-sources`, with both clocks marked missing. A proven fixed clock excludes that register's synchronous inputs from dependency coverage. Asynchronous control inputs still participate, and the register can still be an unclocked source when an asynchronous control can change its output.

`undriven-dependencies` reports nets with no driver in the elaborated design that are traced from register inputs, latch inputs, recognized clock controls or during output-delay checks. Each `CDC-UNDRIVEN` warning identifies one example bit of a net and links to its declaration or open port binding. The warnings appear in source-location order, with hierarchical signal names breaking ties. The check ignores data inputs of registers with a permanently disabled write enable.

Strict CDC reports `unconfirmed-top-selection` when automatic selection chose one root and omitted others. Set **Top module** explicitly in the desktop project editor, set `"top"` in an OpenCDC project, or select `"topSelection": "all"` to analyze every root. An automatically detected single root can pass.

The data cone and dependency fingerprint of an indexed read use the selected bits when its binary index is proven fixed through the hierarchy. Proven read values feed downstream gate and clock analysis, including nested indexed reads. An invalid four-state Verilog read produces X for each missing bit, which can determine an exact comparison that controls a clock. A runtime exact comparison with verified operands can also select an indexed clock. Reachable clock sources remain in the analysis, and a switch that can create a capture edge remains subject to review. The analysis preserves matching or inverted address bits across gates with known operands, scalar comparisons, and binary-preserving conversions. Wide indices retain their high-bit constraints when selecting reachable data. A directly analyzed read with a verified high-bit overflow possibility reports a bounds blocker even when another address is in range. A driven address that can contain X/Z retains its verified numeric targets. An invalid branch supplies the read type’s fill value or leaves the written value unchanged. A partially out-of-range packed Verilog read contributes data dependencies only from its valid bits. Out-of-range VHDL slices report invalid bounds for the entire read. Variable and unresolved indices retain conservative dependencies. Bounds diagnostics from elaboration or from a fixed read observed in the data or clock analysis block Strict CDC.

With `--require-clean`, the JSON report adds `acceptance` with `policyVersion`, `passed`, and `blockers`. Each blocker has a stable `code`, a `count`, and a human-readable `message`. CI can use the exit code and archive the report even when the check fails. A pass means that this analysis reported none of the listed blockers. Hardware signoff still requires evidence for the applicable protocols, constraints, and device implementation.

In the desktop app, click **Strict CDC** in the status bar to see the verdict and blockers in **Report**. For a diagnostic blocker, **View messages** filters the Messages view to its contributing diagnostics. Select a diagnostic and use **Open source** to jump to its location. **Show all messages** clears the filter.

On macOS, use **Search messages** to find text in diagnostic codes, messages, notes, and source paths. Combine the search with a severity filter. When **View messages** opens a Strict CDC blocker during a search, **Back to message filters** restores the search, severity, and selected diagnostic.

**View paths** shows the crossings contributing to a path blocker. **Clear blocker filter** restores the previous path filters. In macOS **View outputs** opens the unwaived output crossings contributing to the blocker. **Back to output filters** restores the previous filter and selection.

In the macOS **Report**, click a path count under **Crossings by clock pair** to open that direction and path relation in **CDC Paths**. **Clear clock pair filter** restores the previous path filters. Lists longer than 100 groups are paginated. The exported HTML report includes every group.

Click a rule's hit count in the macOS **Report** to open all hits for that rule in **Rule Violations**, including waived hits. **Back to rule filters** restores the previous filters and selection.

In the macOS **Report**, **Synchronizer structures** lists up to 100 structures per page. Click a structure's path count to review all of its crossings in **CDC Paths**. **Back to filtered paths** restores the prior path filters and selection.

The **Structure** row in macOS path details shows up to eight paths as direct links. For a larger structure, select **View all … structure paths** to open its full membership in **CDC Paths**.

On macOS, **Output Ports** also offers a review action when a timed output connection has no source clock domain. It opens the timed-output scope in **Skipped Connections** and stays available while filtering reported crossings.

Coverage links open the first incomplete stage, the unsupported RTL table, or the unresolved registers in **Clock Domains**. Select an RTL location or double-click a register to open its source. Clock Domains loads unresolved registers in batches and lists constant clocks separately. On macOS, the desktop report shows unsupported RTL entries in pages of up to 100. The exported HTML report includes all entries.

On macOS, expand a clock or **Constant clock registers** to show its first 500 entries. Activate **Load more registers** to append the next batch. An automatically expanded master clock shows its derived clocks immediately. Activate **Show registers** to review the master's own registers.

Open **Clock Domains → Clock Tree** to review a clock family. The summary shows its number of clocks, clocks needing timing review, and clock-register assignments. Arrows point from the source towards the derived clocks. Amber cards and dashed arrows flag timing to verify. Choose **Next timing review** to jump between flagged clocks across families.

After analysis, choose **CDC findings only**, **Violations only**, or **Review only** in Clock Tree to show the matching clocks and their source chains. The badges, family path review, and family SVG use the selected status. **Direct connections** shows all immediate neighbors and findings for the selected clock. Locating a clock hidden by the filter restores **All clocks** and highlights that clock.

Type part of a clock name into **Find clock in any family**. Choose a suggestion or press Return for a unique match. Clock Tree highlights the matching clock and selects its register group. The SVG also emphasizes the selected clock.

To inspect a small part of a long tree, select a clock and choose **Selected clock and direct connections as SVG…** from the **SVG…** dropdown. The drawing includes its direct source, the selected clock and all directly derived clocks, with timing evidence and CDC counts.

In Clock Tree, choose **Direct connections** to view the same local diagram inside the app. Column headings stay visible while scrolling and remain aligned with their columns during zoom and horizontal panning. Double-click an adjacent clock to move the view to it. **Review selected clock paths** opens the selected clock's CDC findings, and **Back to full family** restores the family zoom and position. In this view, the **SVG…** button exports the local diagram.

In the exported clock tree, long family and selected-clock titles wrap to show the full name. The **Direct connections** SVG also lists full names for any abbreviated neighboring clock cards below the diagram.

Clock cards show the name, frequency, period, and register count. When a visible clock has no period value, the desktop summary and exported clock tree show an **Unknown periods** count. A clock with a reported but unverified period remains in timing review. The direct-connections view counts only its displayed clocks. When long names would look alike after wrapping, Clock Tree and CDC Flows show the part that distinguishes them and the final name component. Full clock names remain available in tooltips and the offline report index. The drawing opens at a readable scale. Drag to pan, or choose **Fit all** to see the whole family. Double-click a card to select its register group. **SVG…** exports the family with its summary and legend. The SVG fits the viewing area in macOS Quick Look and retains its original vector dimensions for import.

After CDC analysis, clock cards use separate red badges for unwaived violations and amber badges for paths that need review or have potential risk. The family and selected-clock summaries distinguish the same counts. Families with the most violations appear first. Choose **Review CDC paths** to see all findings, or select a count in the summary to open its status for the family or selected clock. Right-click a clock card to review its violations or paths that need review. **Back to filtered paths** restores your previous CDC Paths view. Rerunning the same project keeps the clock review when the scope can be identified and still has matching findings. The SVG includes the counts.

Switch the diagram to **CDC Flows** to see affected launch and capture clocks. Choose **Selected family** or **Whole project**, search either clock name, and limit the view to violations or review paths. Double-click a direction to open its matching findings in CDC Paths. **SVG…** exports the current page with its selected arrow highlighted. Use **Selected direction as SVG** in the dropdown or **Export this direction as SVG** in the arrow menu for a drawing of one direction. **All matching directions as HTML with SVG** exports a single offline file with page and direction indexes and the active filters.

In the offline direction index, search by clock name and select a result to jump to its arrow. When the report contains both kinds of findings, use **Findings** to show directions with violations or review findings. A direction with both appears in either filter. **Save SVG** next to an entry downloads that direction. When both directions of a pair are present, **Compare** opens them together, and **Save SVG** in the comparison downloads both arrows. The downloaded SVG includes the full forms of abbreviated clock names and the report's exported scope and status filter.

In a narrow browser window, turn on **Actual size** to read the SVG at its original size, centered on the arrows and counts. Scroll the drawing horizontally to inspect the launch and capture clocks. With the drawing focused, use the left and right arrow keys to pan. The size setting applies to report pages and comparisons. Turn **Actual size** off to fit the whole drawing to the available width.

Use **By endpoint** to search the launch and capture names separately. When both fields have text, both endpoints must match. Leave one field blank to match the other endpoint only. Switching search modes keeps each mode's search terms.

Each direction shows separate count badges for violations and review findings. Violations use a solid red line and review findings use a dashed amber line. A direction with both uses both lines and one arrowhead. Click an arrow or either endpoint card to select the direction. The text below the diagram shows both full clock names and the counts for the active status filter. You can copy the names or use **Selected direction as SVG** to export the selected arrow. The on-screen diagram, SVG, and offline HTML use the same labels and styling.

In the desktop summary above the diagram, red and amber count labels match the arrow badges. On a paginated diagram, **This page** reports the visible directions and **All matching directions** reports the full filtered scope.

With the CDC Flows canvas focused, press **Up** or **Down** to step through the filtered directions across pages. **Home** and **End** jump to the first and last matching directions. **Return** opens the selected direction's paths.

When results span several pages, **This page** counts the paths shown on the current page and **All matching directions** counts paths across the active scope and filters. **Review only** orders directions by the number of review findings.

From a violation or review path, select **Show in CDC Flows** in Path Details to highlight its launch-to-capture arrow. If the current filters hide the path, the diagram temporarily shows its direction and verdict. **Back to filtered flows** returns to your previous filters and page.

CDC Flows fits both endpoints within the available width and scrolls vertically on tall pages. The **Launch** and **Capture** headings stay visible while scrolling and follow their columns during zoom and horizontal panning. **Fit all** shows the entire page. Rerunning the same project keeps the diagram scope, search, status filter, and manual zoom and pan for the matching direction. Active review panels stay visible, and CDC Paths restores the selected path when its identity is still unique. Opening a project clears the previous review.

On macOS, find a launch or capture clock by typing part of its name in **Relations**. The matrix highlights the selected pair and displays the evidence for both directions. Use **⇄** to reverse the selection. Right-click a derived clock in **Clock Tree** and choose **Review relation from master** to open its exact pair.

In **Relations**, choose **Show CDC paths** to review the crossings for the selected direction. The path table includes both clock edges and preserves each path's timing exception and classification. Choose **Clear clock pair filter** to return to your prior filters.

Choose **Show in CDC Flows** to highlight the same direction on the diagram. The arrow includes the direction's violations and review findings. If a flow filter excludes part of that result, the diagram temporarily shows the selected direction. **Back to filtered flows** restores the previous filters and page.

In **CDC Flows**, right-click a direction and choose **Review clock relation** to read its timing evidence in **Relations**. **Show reverse direction** highlights the opposite arrow when it has findings. **Compare both directions** shows both arrows and all their findings together. Select **SVG…** in the comparison to export both arrows. **Back to filtered flows** returns to the previous direction and filters. The menu also opens the direction's paths using the active status filter.

Standalone SVGs exported from a single direction or from the desktop comparison list abbreviated endpoint names in **Full clock names** below the diagram. The names are visible vector text. A clock shared by both directions appears once in the list.

In macOS CDC path details, click either clock name to highlight it in **Clock Tree** and select its register group. Click the clock-pair relation to open the matching direction in **Relations**. Paths from an unclocked reset input link to the capture clock.

In macOS **Relations**, evidence backed by a source location includes a filename and line link. Each direction links to its own evidence, such as the clock definition or a directional timing exception.

In **Clock Domains → Max-delay limits**, review clock and path scopes, endpoints, and literal or Tcl-derived limits. Double-click any row with a source location to open its constraint. On macOS, the tab reads entries on demand.

**View skipped connections** opens the source or destination connections contributing to a missing clock domain blocker. Double-click the source or destination column to jump to its location. The source blocker counts distinct source nodes. The detail view lists the destination kind. JSON uses `destinationRegister` for registers and `destinationLatch` with `destinationKind: "latch"` for latches.

For a skipped primary input feeding a register, the detail view and HTML show the connected input bits and the register's capture clock and edge. JSON exposes `sourceBitRanges`, `sourceBitsComplete`, and `captureClocking` on the connection. Incomplete bit traces and unresolved clock branches are marked for review. The capture clock describes the receiving register in the RTL. External launch timing requires an input timing constraint.

**View loop cuts** opens the combinational dependencies cut while tracing CDC cones, including timed outputs and feedback through direct assignments or port bindings. Select either endpoint in the desktop report to open its source. Each row records a cut made during traversal, and a physical loop can produce more than one cut. On macOS, the desktop report shows every cut in pages of up to 100. The exported HTML report previews up to 500 cuts. Use **File → Export JSON Report** on macOS to save every cut in `cdc.combinationalLoopCuts`. Each endpoint has a signal name, a source location when available, and a zero-based `outputBit` offset. A `null` offset represents a whole-cell cone.

Each JSON object in a project manifest requires unique field names. OpenCDC validates integer versions and analysis options before loading HDL.

Waiver files with duplicate JSON fields block Strict CDC. The reported location identifies the object to review.

**File → Export HTML Report** and `--require-clean --html report.html` include the verdict, policy version and blocker counts. Links go to the first matching diagnostic, displayed path or unwaived output, or to the relevant coverage section. The report notes truncated path and register details.
The HTML preview shows up to 500 skipped connections per blocker. JSON includes the full lists under `cdc.skippedConnections.fromUnclockedSources`, `cdc.skippedConnections.toUnclockedDestinations`, and `cdc.skippedConnections.toTimedOutputs`. Double-click the constraint location of a timed output connection to open the SDC or XDC file. Node IDs identify nodes within a single analysis.

A literal `-group` on the line immediately following `set_clock_groups` is a separate Tcl command when the preceding newline has no continuation. OpenCDC reports `CON-CLOCK-GROUP-CONTINUATION` and skips the incomplete clock grouping. Put the groups on one line or add a backslash immediately before each continued newline.

OpenCDC skips a `set_clock_groups` declaration with an unknown option, a missing option value, a stray positional argument, or a non-clock object passed to `-group`. The report keeps crossings visible and records the constraint diagnostic.

A physical clock query such as `get_clocks -of_objects` can reach an unresolved branch. The clock group reports the endpoint and preserves CDC checks for pairs whose separation is uncertain. Timing exceptions use only confirmed members of the collection, and report any unresolved physical endpoint. An unresolved clock-level exception keeps an otherwise unknown launch-to-capture relationship visible even under `assume_sync`. Confirmed exceptions and verified relationships retain their normal behavior. For exceptions that select only clocks, edge and setup or hold restrictions limit which crossings stay visible. Exceptions that name physical endpoints keep the affected register bits or output dependencies visible when the endpoint and the unresolved clock selection or limit apply to the same path. For a register dependency, confirmed endpoint exceptions that together cover setup and hold keep the matching crossing visible as asynchronous under `assume_sync`. Recovered data paths with different endpoint evidence are reported separately. Register data and control fingerprints include every clock pair and edge covered by the report row. For aggregate rows, the reports list these pairs. Bus data fingerprints also identify the actual source bits that feed each covered destination bit. Cones that exceed the dependency tracing limit stay in the report with unverified dependencies. A fingerprint waiver requires verified dependencies. Review existing enable and synchronous-reset fingerprint waivers after updating. These fingerprints also cover the control source bits, direct inversion or final control operation, and the synchronous reset values. CDC-003 still considers the physical bus width. An asynchronous reset fingerprint covers all receiving registers, the source bits of each reset control, the clock edges, and the reset values. A dynamic load that cannot be verified stays visible and cannot be waived by fingerprint. Re-review existing asynchronous reset fingerprint waivers after updating. A physical `-master_clock` selection for a generated clock skips fixed binary branches and requires an unambiguous selection with no unresolved branches. An active target keeps its declared timing when another target of the same clock is fixed. A cycle in master clock dependencies blocks Strict CDC and identifies each participating clock and its constraint location. Crossings whose timing depends on the cycle remain visible for review. A missing master or a master with only fixed or non-binary targets also leaves dependent timing unverified. A physical master with a usable clock edge can still establish a timing relationship when its period is unspecified. With `get_clocks -include_generated_clocks`, a descendant whose master dependencies are unavailable remains a possible member. A filter can rule it out, or a separate explicit selection can confirm its membership.

If a Tcl clock collection or waveform is unavailable while reading constraints, OpenCDC leaves dependent conditions and loops unresolved. A collection confirmed to be empty still has size zero. Quartus collection commands use confirmed clock selections, including filters and modeled clock pins. A saved clock member keeps its declaration identity. If that declaration is replaced, dependent Tcl conditions or constraints require review. A fresh query can select the replacement. A confirmed physical clock query also keeps its original members, including a confirmed empty result. Declared and modeled clocks retain the queried pins or nets when Tcl returns or combines their members. Multiple physical endpoints that confirm the same clock contribute one collection member. Quartus `add_to_collection` also merges confirmed members by clock identity across separate queries, preserving their endpoint evidence. Input and output delays resolve combined clock selections in the completed clock model and require a single verified reference clock. A deferred numeric delay must resolve to a finite value before the constraint takes effect. If it remains unresolved, the report identifies the constraint line and any earlier valid delay still applies. Modeled clocks also retain their verified properties. A filter or generated-clock expansion evaluated later still uses physical members confirmed when the query ran. Physical queries that need clock tracing are resolved during analysis. A wire alias can identify any usable target of a clock declaration, including a secondary target without register loads. The nearest declaration on that wire determines the selection. A clock group that contains a stale member keeps potentially affected crossings visible, including in projects set to assume synchronization for otherwise unknown clock relations. This covers clocks now reaching any of the retired declaration’s original targets as well as a clock reusing its name. A deferred filter checks the original and current clock properties as separate alternatives, keeping a crossing visible if either alternative can match. Mixed lists containing both clock objects and text require review. `query_collection -list_format` preserves clock names containing spaces as single items. A deferred `get_clock_info -period` can supply a maximum delay once the final clock model verifies a unique clock and its period. A confirmed empty physical selection contributes no members to a combined period query. The `unresolved-tcl-constraints` blocker links to these diagnostics. While such a blocker is present, the suggested SDC marks generated clocks and clock groups for review and retains primary clock suggestions.

After reading all constraint files, OpenCDC checks any clock periods Tcl used before later clock declarations. If the final period changes or cannot be verified, OpenCDC reports `CON-TCL-DEFERRED-PERIOD` and evaluates the constraints again with the affected reads deferred. This covers `get_property PERIOD`, `get_clock_info -period`, and clock filters using `PERIOD`. A verified period on the same clock source remains usable after an equivalent redeclaration. Quartus `get_clock_info -waveform` and `-duty_cycle` are checked against their respective final values. Changed or unverified reads produce `CON-TCL-DEFERRED-CLOCK-SHAPE`. A phase change preserves a duty-cycle read when the percentage stays the same. OpenCDC also checks `get_clock_info -type` and the `IS_GENERATED`, `IS_USER_GENERATED`, `IS_VIRTUAL`, and `MASTER_CLOCK` properties when Tcl resolves a clock filter. Changed or unverified metadata reads produce `CON-TCL-DEFERRED-CLOCK-PROPERTY`.

When Tcl extracts clock names as text through `get_clock_info -name`, `get_object_info -name`, `get_node_info -name`, or `query_collection`, OpenCDC also verifies the final name binding. A declared name remains valid if it identifies the same set of targets. If a declaration takes over an inferred clock's display name, Tcl code that used the old inferred name needs review. When Tcl interpolates clock objects into strings or uses them as text in expressions, array indices, and regular expressions, OpenCDC resolves the collection's member names and applies the same final binding check. A whole word consisting of a single variable or command substitution retains the clock objects for collection commands.

Under `assume_sync`, when constraint re-evaluation discards a clock group, its previously selected clocks and physical targets remain evidence for review. An otherwise unknown relationship in that scope stays visible in CDC results. Verified final relations and ordinary unknown pairs outside the scope continue to follow the project's constraints and policy. When re-evaluation discards a supported false path or datapath-only maximum delay, OpenCDC uses its original clock, edge, check and endpoint scope to identify crossings that still need review. Final timing exceptions keep their normal precedence.

If Tcl re-evaluation leaves a previously timed I/O port without verified timing, `CON-TCL-DEFERRED-IO-DELAY` identifies the affected port bits, missing min/max and rise/fall slots, and previous reference clock, edge, and pin. Each active `-add_delay` reference is checked independently. The coverage check uses final delays, Quartus output timing rules, and whole-port false paths. CDC domain assignments use the final resolved delays.

When a `set_clock_groups` declaration is skipped because of a missing continuation, invalid or unsupported arguments, or overlapping members, the suggested SDC asks for a review before adding asynchronous groups.

A failed `get_clocks` query leaves any consuming constraint or Tcl condition unresolved. A valid query with no matching clocks still returns an empty collection.

The same rule applies to failed port, pin, net and cell queries, including queries nested inside `get_clocks -of_objects`. If a traversal specifies an unsupported object type, its result remains unresolved as a whole.

Tcl list operations can count, index, and iterate known lists that contain physical objects and literal text. Object-only queries and timing selectors report mixed collections for review when they require object identity for every member.

The export also checks whether a proposed clock name would change membership in an existing group specified by clock names or glob patterns. It marks any affected clock for review and leaves its declaration out of the executable suggestions.

The same check covers clock references in I/O delays, min/max delay endpoints, named clock selections in timing exceptions, and `-master_clock` references in existing generated clocks. The exporter checks retained `get_clocks -filter` and `-include_generated_clocks` results against proposed names and clock kinds. It also checks clock properties already read by Tcl, including master-clock names and derived timing. A missing period used by a filter, timing expression or recorded Tcl read keeps the affected declaration under review.

Clock suggestions use elaborated design names and verify that each port, pin or net selects the intended bit. Input clock targets preserve declared vector and array indices. The exporter preserves dots inside generate-scope names and marks targets that cannot be selected uniquely for review.

Suggested base clocks preserve periods verified by the clock model and mark modeled timing for review. Unknown periods retain a `TODO` placeholder. Quartus suggestions specify nanoseconds explicitly so another file's default time unit cannot scale the period on readback.

For fabric dividers with a known startup state, generated-clock suggestions can use either an explicit master waveform or the standard waveform of a declared base clock. An inferred or generated clock period alone supplies no waveform evidence for this check.

A counter that increments or decrements by one and synchronously reloads a constant at a fixed terminal count can also supply exact generated-clock edges and duty cycle. Its initial value must be within the counter's repeating range, and the selected bit must have one rising and one falling edge per repeating waveform. Irregular pulse trains, externally controlled counters, and unknown startup timing are marked for review.

The exporter lists cascaded fabric dividers in master order, including any base clock it proposes. A downstream suggestion can use the startup waveform of an upstream suggestion that was emitted with verified edges. This includes falling-edge captures before the upstream clock's first rise. When the exporter withholds an input clock, an opaque output clock, or a fabric divider, dependent dividers are marked for review. This check follows dependencies through automatically derived vendor clocks.

OpenCDC validates the supported timing-exception forms before applying them. It evaluates Tcl `list`, `concat`, and procedures that return endpoint collections. A lone launch or capture clock applies to matching register paths. Coverage of a crossing with multiple candidate clock pairs requires every pair in that crossing to match. Several path exceptions can jointly cover the actual data-bit dependencies and both timing checks of an aggregate crossing. The report records joint coverage in the path notes. An exception-based waiver must match every clause in the path's displayed timing exception. Joint coverage across data bits remains available for review by path fingerprint. Suggested clock groups preserve one-sided clock scopes. `set_false_path` takes options only, and `set_max_delay` takes one numeric delay. When the delay depends on a clock period that is resolved later, OpenCDC can still identify the endpoints. Output CDC checks honor a matching false-path exception. A maximum-delay constraint alone leaves the output crossing visible.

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

Project field names are case-sensitive. Unknown top-level fields and unknown keys in source (`file`, `library`) or constraint (`file`, `ref`) objects are errors (`PRJ-SCHEMA`), with the manifest location. For example, `paramters` does not select HDL parameters: use `parameters`. The configuration is checked before expanding file lists. Invalid configurations return CLI exit 2 in ordinary and strict modes; strict findings in a valid design retain their usual exit codes.

Path values must not contain an embedded NUL (U+0000), including JSON `\u0000` escapes. Such a value cannot name the complete file and is rejected with `PRJ-SCHEMA` before dependencies are expanded. File lists containing an actual NUL byte are also rejected at the original list line and column. Literal backslash escape text and Unicode file names retain their existing handling.

A source ending in `.f` is a Verilog file list, as simulators and many IP libraries use them (the `Makefile`s of Alex Forencich's taxi library name `taxi_eth_mac_1g_rgmii_fifo.f`). Its entries are relative to the list's directory: source files, nested lists (`other.f`, `-f other.f`, `-F other.f`), explicit library files (`-v cells.v`), library search directories (`-y cells`), library suffixes (`+libext+.v+.sv`), `+incdir+dir` and `+define+NAME=value`. Comments (`//`, `#`) are skipped. `PRJ-FILELIST` gives the number of sources read from lists. A list that cannot be read is an error.

Each `-v` file is its own Verilog compilation unit. It supplies module definitions for instances, while implicit top selection uses the design sources. A named library module can be the explicit top. If a file also appears as a direct source, its direct entry takes precedence.

File lists also accept `-Idir` or `-I dir` for include directories, and `-DNAME=value` or `-D NAME=value` for macros. Include paths are relative to the file list that contains them. Double quotes can group paths containing spaces. Quotes in a value such as `-DLABEL="FAST"` remain part of the Verilog macro. A missing argument or empty macro name is an error at the original file-list line.

Empty `+incdir+` and `+define+` options, including empty quoted operands, are configuration errors at the original file-list line. CLI analysis returns 2 before running the design. Valueless macros such as `+define+FLAG` and empty values such as `+define+EMPTY=` remain valid.

The parsed-file inventory contains resolved disk paths, including real headers. Internal preprocessor buffers used for command-line macros are excluded from the desktop file list and JSON inventory. A real file remains visible even if its filename resembles an internal buffer name.

OpenCDC searches `-y` directories in file-list order. In each directory, it tries `<definition name><suffix>` in the `+libext+` order, defaulting to `.v` then `.sv`. Search resolves definitions referenced from Verilog, their dependencies and an explicitly named Verilog top. An elaborated VHDL component or direct entity instance can also request a missing Verilog module from these directories. For basic VHDL names, the lookup ignores ASCII case in the filename. Multiple matching spellings in the same directory for a suffix produce `FE-LIBRARY-AMBIGUOUS`. Verilog module binding remains case-sensitive. Each located file is a separate library unit. The desktop Project Explorer and the JSON report list the files found by library search. An unavailable search directory generates a warning and blocks strict acceptance.

Double-quote paths containing spaces, for example `-f "board rev B/rtl list.f"` and `+incdir+"shared include"`. Within double quotes, comment markers and `+` are kept as part of the path or macro value.

Each ignored file-list option is reported with its source location. Normal analysis uses the sources OpenCDC resolved. Strict CDC blocks acceptance under `ignored-file-list-options` until the project supplies those compile inputs in a supported form.

In the desktop project editor, add `.f` files on the **Sources** tab. The editor shows the declared lists and files in compilation order. Saving keeps the list references, so later changes to their sources, include directories and defines take effect on the next analysis.

`options.unknownClockRelation` sets how clock pairs with an unknown relation are treated.
* `report` (default): analyze them as asynchronous and flag them for review.
* `assume_async`: analyze them as asynchronous without the review flag.
* `assume_sync`: assume synchronization for independent clocks without a known timing issue. Crossings affected by conflicting clock groups or unverified clock logic remain in the report.

Different clock names alone never make two clocks asynchronous.

An unqualified clock-level `set_false_path` or `set_max_delay -datapath_only` makes the two clocks asynchronous for CDC analysis, including clocks derived from the same source. The analyzer checks the crossings because these timing exceptions leave paths untimed.

On clock collections, `-rise_from` and `-fall_from` select launch edges, and `-rise_to` and `-fall_to` select capture edges. An edge-qualified false path between clocks affects the matching direction and edge pair when it excludes both setup and hold. Distinct setup and hold declarations can cover the same pair. A false path targeting an output port also needs to cover both checks to exclude its output CDC finding.

`options.minSyncStages` (default 2) is the minimum flop-chain length accepted by CDC-002, and the minimum reset synchronizer length for CDC-006. A reset stage exposed at a top-level output before that depth receives CDC-006, including a failing bit hidden in a shared register or grouped reset path. Unknown release values remain visible as unverified conditions. A reset chain in a packed word covers only its actual stage bits. Ordinary data bits loaded by the same asynchronous reset retain their CDC-006 risk, and the report lists those bits.

`options.topSelection` applies when `top` is not given: `all` (default) analyzes every root module (one that no other module instantiates); `deepest` analyzes only the root with the deepest hierarchy, then the most instances (`FE-AUTO-TOP` names it and the roots left out), as a synthesis tool elaborates one top. `options.gowinPrimitives` (default false) models the Gowin cells with generic names (`CLKDIV`, `OSER10`, …, see [docs/primitives.md](docs/primitives.md)). Both are set when a Gowin project is imported.

`verilogFilesSystemVerilog` (optional, with `"language": "systemverilog-2017"`): `.v` files are read as SystemVerilog too, as Gowin EDA does with its SystemVerilog setting. By default a `.v` file of a SystemVerilog project keeps the Verilog-2005 keywords, as in Vivado, so that a Verilog signal named `logic` or `int` stays an identifier.

`waivers` lists waiver files (see [docs/waivers.md](docs/waivers.md)).

`vivadoClockReports` (optional) lists outputs of Vivado `report_clocks` (or `report_timing_summary`). Their clocks are matched to the clock model by source pin or name, and differing periods are reported as `VIV-PERIOD-MISMATCH`. The CLI option `--vivado-clocks <file>` adds a report for one run.

`vivadoIpClockConfigs` (optional) lists original Vivado PCIe4 UltraScale+ configuration Tcl files. The analyzer reads their declared `user_clk` periods for matching black-box instances. See [Vivado IP configuration](docs/vivado-ip.md#pcie-user-clock-from-an-original-ip-configuration).

`tclSourceDirs` (optional) lists directories searched for relative `source` paths in constraint scripts, after the directory of the sourcing file. Set it to the directory Quartus or Vivado runs the scripts from when the scripts are written relative to it (e.g. `source ../lib/eth/syn/quartus/eth_mac_1g_rgmii.sdc`). All constraint files of a project share one Tcl interpreter, so procedures defined in one file can be called in the files listed after it.

On macOS, the constraint interpreter supports Tcl `regexp` with the system Tcl framework. Match results and capture variables are available to subsequent constraint commands and expressions.

A `constraints` entry `{"file": …, "ref": "<module>"}` is a scoped constraint file, as Vivado's `read_xdc -ref`: it is run once in every instance of the module (or for the top module itself), each run with its own Tcl variables, with object names relative to the instance (`get_cells s1_reg`), `get_ports` naming the instance's ports, and `-hierarchical` searching below the instance only. A module the design does not instantiate is noted (`CON-UNMATCHED`, info). In the GUI project settings the module is the second column of the constraints table. In a scoped file, `current_instance` moves within the instance only.

`ipRepositories` (optional) lists Vivado IP repositories (`ip_repo_paths`). An IP given as `.xci` that OpenCDC does not model is looked up there by its `component.xml`, and its HDL is analyzed (see [docs/vivado-ip.md](docs/vivado-ip.md)).

`options.unknownModules` defaults to `blackbox` for new projects and existing projects that omit the option. Analysis continues with a warning for each unknown module instance. The desktop **Report → View unknown module coverage**, HTML report and JSON `cdc.skippedConnections.unknownModuleBoundaries` list these instances and their visible port connections. The **Skipped Connections** view also lists known downstream dependencies that lack a source clock. Internal paths and crossings through the unknown modules remain unverified and block strict CDC acceptance. Use `"unknownModules": "error"` or the **Error (stop the analysis)** choice in project settings when unknown modules should stop the run.

The option also applies to VHDL components and entities with no implementation, including components left open by a configuration. VHDL declarations supply available port directions. For an instance without a declaration, directly connected signals are recorded with unknown port directions.

`options.minSyncStages` defaults to 2 (range 1–8). A value of 1 remains available for ordinary structural analysis. Strict CDC policy 284 blocks actual one-stage synchronizers and first-stage top-level readers accepted through that lowered minimum under `single-stage-synchronization`: the setting does not provide device timing or reliability evidence. On macOS, pending one-stage synchronization appears as Needs review in the CLI, path filters, clock review counts, schematic and HTML/SVG reports, with its timing/reliability reason. Raw rule status and machine report fields are retained. Two-stage chains whose visible outputs use the second stage, constant-masked outputs, and same-domain connections remain eligible. To record an explicit review of a particular one-stage path, keep the normal minimum and use the existing path-specific CDC-002 waiver workflow (CDC-006 for reset synchronization).

`options.reconvergenceDepth` (default 2, range 0–8) bounds CDC-005 reconvergence and CDC-008 multi-bit output analysis after the final synchronizer stage.

Output ports are checked when `set_output_delay -clock <clk>` names the clock the receiver samples them with: every register or input with a clock domain that drives the port must be synchronous to that clock (`CDC-OUTPUT-CLOCK` otherwise, one warning per constraint and driver clock). `set_false_path -to [get_ports …]` exempts a port (with `-from [get_clocks …]`, only the drivers of those clocks); a waiver for rule `CDC-OUTPUT-CLOCK` covers a reviewed one (see [docs/waivers.md](docs/waivers.md)). Each output fingerprint covers the source bits feeding every port bit, the clock edges, and the active timing checks. Review existing output fingerprint waivers after updating. A name-based waiver must cover every driver and port in the group for each named selector. The JSON result (`cdc.outputCrossings`) and the HTML report identify groups with unverified dependencies.

An effective `set_input_delay -clock <clk>` defines an input's launch clock and edge. When a physical clock input also drives data or control logic, CDC checks both transitions of its own clock. Other inputs without timing evidence are listed as `CDC-NO-DOMAIN`. CDC-006 checks the release of asynchronous resets from inputs without a clock domain. Declare a reset that is synchronized outside the design with `set_input_delay -clock`. If a permanently asserted reset keeps every bit of a register at its power-up value, the analysis skips the lower-priority resets of that register. When an asynchronous branch leaves bits unassigned or assigns them their current values, the analysis applies their hold condition to clocked writes and lower-priority asynchronous resets for those bits. A permanently asserted synchronous reset can also prove that a bit stays at its power-up value if every reachable asynchronous load preserves it. The same proof applies when every possible clocked data write preserves that value. Behavioral IP activity placeholders retain their modeled clock domains.

Paths are relative to the project file. All sources form one compilation unit, in the order listed, as in FPGA vendor tools. `language` is one of `verilog-2001`, `verilog-2005` or `systemverilog-2017`; without it, a project that has `.sv`/`.svh` sources uses `systemverilog-2017`, otherwise `verilog-2001`. In Verilog modes, SystemVerilog keywords such as `logic` and `bit` are accepted as identifiers.

The desktop project's **Verilog standard** selector defaults to **Automatic (from source files)** for new projects. It uses the expanded source list each time the project loads. Save and Save As retain the automatic setting or the explicitly selected standard.

On macOS, relative paths use the directory of the manifest reached through a symbolic link. Desktop saves through the link also use the target directory.

Vivado, Quartus, Gowin and Diamond exports retain missing HDL and supported timing files that the importer can identify by path. Strict CDC reports read errors after reopening the exported project. After restoring the referenced files, analyze the same project again.

#### Vivado projects

A Vivado project (`.xpr`) can be given wherever a project is expected (`opencdc analyze`, `opencdc waivers`, the GUI's *Open Project*): it is imported each time from the files of its current synthesis run, so the analysis follows the project as it is edited in Vivado. `opencdc import <project.xpr> [-o <project.ocdc.json>] [--force]` writes it as an OpenCDC project instead, to add waivers, options or files Vivado adds by script; in the GUI, *Save As* does the same. A Vivado project itself is never written. The import takes:
* the sources of the current synthesis run's source set that are used in synthesis and not disabled (HDL, `.xci`/`.xcix`, `.bd`), in the project's order, with each VHDL file's library (the project's default library `xil_defaultlib` when none is set); IP in a file set of its own, unless a listed block design or core container brings it;
* Verilog headers (`.vh`, `.svh`, `.h`, files marked as global includes) as include directories, not sources: Vivado finds them by name;
* the top module, Verilog defines, include directories (`VerilogDir`) and generics of the source set;
* the run's constraint files (XDC, SDC, Tcl) used in synthesis or implementation, scoped to their module when Vivado scopes them (`SCOPED_TO_REF`); a file scoped to a cell only is not read (`PRJ-XPR-SCOPED`);
* the project's IP repositories.

Vivado import reports missing files (`PRJ-XPR-MISSING`), netlists (`PRJ-XPR-NETLIST`), disabled sources (`PRJ-XPR-DISABLED`), and memory initialization, simulation-only and other files (`PRJ-XPR-SKIPPED`). Paths use Vivado's variables (`$PPRDIR`, `$PSRCDIR`, `$PGENDIR`, `$PIPUSERFILESDIR`, ...), resolved against the `.xpr`'s directory. Files that a build script adds to the project after it is opened (as in Loongson's chiplab, which adds the CPU) are not in the `.xpr`: import the project and add them to the OpenCDC project.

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

`constraintDialect` accepts `auto` (default) or `quartus`. Quartus imports set `quartus` so plain timing-exception endpoints retain Quartus keeper semantics after saving and reopening. For an existing OpenCDC project, set **Constraint dialect** to **Quartus SDC** in the project editor to apply the same interpretation.

#### Gowin projects

A Gowin EDA project (`.gprj`) can be given wherever a project is expected, as a Vivado or Quartus project; `opencdc import` writes it as an OpenCDC project. The import takes:
* the enabled design files of the file list (`file.verilog`: `.v`, `.sv`, and `.vo`; `file.vhdl`) in order, and the timing constraints (`file.sdc`);
* from the synthesis settings in the project's `impl` directory (`impl/<project>_process_config.json`, or `impl/project_process_config.json` of older Gowin EDA versions): the top module (`TopModule`), the Verilog standard (`Verilog_Standard`: `Vlg_Std_Sysv2017` reads every Verilog file as SystemVerilog 2017, `.v` files included; `Vlg_Std_2001` reads Verilog 2001), the include directories (`IncludePath`);
* without a top module, Gowin EDA chooses the top itself: OpenCDC analyzes the root module with the deepest hierarchy (`options.topSelection: deepest`, `FE-AUTO-TOP`);
* the Gowin cell models (`options.gowinPrimitives`).

Gowin models include `SP` RAM and a restricted static GW5 PLL configuration. The Gowin FIFO 3.0 CDC model supports standard equal-width, independent-clock configurations with optional occupancy counts, a single constant almost-empty threshold, and B-SRAM registered reads. OpenCDC checks the adjacent `.ipc` against the protected source's public wrapper. The Gowin DVI TX 1.0 model uses the wired RGB capture and TMDS launch clocks. See [primitive limits](docs/primitives.md) and the [Gowin HDMI validation](docs/progress/stage-95.md).

Reported: missing files (`PRJ-GPRJ-MISSING`), disabled files, physical constraints (`.cst`), analyzer configurations (`.gao`) and other files (`PRJ-GPRJ-SKIPPED`), unreadable settings (`PRJ-GPRJ-CONFIG`). In Gowin SDC files, `//` starts a comment, also after a command; `report_timing` and the other reporting commands are ignored.

Export retains the paths of missing enabled HDL and SDC files. Analysis reports the read errors in both the original and the exported project. Once the inputs are restored, reopen or analyze the saved project again.

Gowin `get_pins` also resolves an exact original hierarchy path when the post-layout netlist stores that path as one escaped instance. Direct matches take precedence, and multiple flattened matches leave the target unresolved. See the [Cam2DVI clock pin verification](docs/progress/stage-gowin-flat-netlist-clock-pins.md).

To use a generated Verilog netlist, repeat `--gowin-netlist <file.vo>` on `opencdc analyze` or `opencdc import` with a `.gprj` input. Paths can be absolute or relative to the Gowin project directory. OpenCDC replaces the enabled `.v` or `.sv` with the same directory and filename stem at its position in the source list. Each selection is reported as `PRJ-GPRJ-NETLIST`. In Qt, use **File → Open Gowin Project with Netlists**. Use **Add Netlists** for each directory, then click **Open**. **Save Project As** records the selected sources in the saved OpenCDC project.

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
* the constraints: the enabled Lattice Synthesis Engine constraints (`.ldc`), the enabled implementation preferences (`.lpf`), and enabled `.sdc` and `.fdc` files;
* the top: the implementation's `top`, else its `def_top`, else the source marked `top_module`.

Reported: missing files (`PRJ-LDF-MISSING`), excluded and other files (`PRJ-LDF-SKIPPED`), IP modules without generated HDL (`PRJ-LDF-IPX`), the implementations not imported (`PRJ-LDF-IMPLEMENTATION`). If the selected implementation lists multiple distinct enabled files of type LPF or LDC, OpenCDC reports the candidates in `PRJ-LDF-LPF` or `PRJ-LDF-LDC` and stops the import so the active file can be selected.

OpenCDC reads the supported timing commands in the LDC before the LPF. When both files declare the same primary clock name, targets, period and waveform, the clock keeps its identity and the timing evidence from the synthesis constraints. A conflicting declaration still produces a duplicate-clock diagnostic.

Preference files (`.lpf`, also listed directly in an OpenCDC project) provide timing preferences. `FREQUENCY PORT|NET "<name>" <value> MHZ` and `PERIOD PORT|NET "<name>" <value> NS` define clocks. The unit can follow the number directly, as in `25MHz`. `BLOCK PATH FROM CLKNET "a" TO CLKNET "b"` declares a directional false path. A `CLKNET` endpoint can pair with another `CLKNET` endpoint. `PORT` and `CELL` endpoints can be combined. The reader recognizes Diamond's trailing slash on a cell name.

On macOS, `BLOCK NET "<net pattern>"` and `BLOCK COMP "<instance>" PIN "<pin>"` add a timing exception to paths that pass through the selected net or pin. `BLOCK BUS "<name>"` uses the named `DEFINE BUS` in the same file and applies to paths through any of its members. Each `NET` member must name one resolvable net or bit. CDC findings still report the underlying crossing and its assessed risk. Missing terminators, incomplete values, and invalid block endpoints require review. Other timing preferences such as `MULTICYCLE`, `MAXDELAY`, and global `FREQUENCY` appear in one `CON-LPF-IGNORED` note. Physical preferences such as `LOCATE`, `IOBUF`, and `SYSCONFIG` are skipped. `BLOCK INTERCLOCKDOMAIN PATHS` requires explicit clock pairs in `BLOCK PATH` for OpenCDC analysis.

An LPF period preference can retain the verified master of a direct input alias or a fixed ECP5 PLL output. The derived period must agree with the preference. The clock keeps its LPF name and location. Exact PLL phase and duty cycle require waveform evidence.

When a declared clock period conflicts with a verified generator ratio, OpenCDC retains the declared value for review and withholds period-dependent timing expressions. Explicit numeric constraints can still use the clock identity and verified structural ancestry.

`INPUT_SETUP` and `CLOCK_TO_OUT` assign named I/O ports to an explicit `CLKPORT` or `CLKNET` reference. The reader keeps setup and hold checks separate and derives the external setup budget from the verified period for direct absolute timing preferences. `INPUT_DELAY` and `OUTPUT_DELAY` already specify that external budget. Source-synchronous `CLOCK_TO_OUT` MAX/MIN with `CLKOUT PORT` also checks the launch reference and observes the receiver clock at the named output pin. Warning `CON-LPF-CLKOUT` marks unresolved references at the original preference line. Grouped targets and phase options still require review.

Verified with the f32c SoC on the ULX3S (ECP5, VHDL: 350 registers, two PLLs, the DVI framebuffer's crossings into the pixel clock) and the Yellowstone/Liron disk controller (MachXO2: a SCUBA ROM of four `DP8KC`, registers clocked by the Apple II bus strobe).

The Colorlight ECP5 board also exercises the built-in `IB`, `DELAYG`, and `PDPW16KD` models. The RAM model keeps write and read domains separate and exposes both port dependencies in CDC reports. See [primitive coverage](docs/primitives.md) for supported modes.

Constructs that yosys accepts are read the same way: a `(* full_case *)` case lists the values that matter (the others are don't-cares, no latch); a parameter test around the reset if of an edge-sensitive block (`always @(posedge clk or posedge rst) if (IRQ) begin if (rst) ...`) selects its branch; an input port that its module drives on every bit (the `D_IN_0` of an `SB_IO` driving the port the instances leave open) is read as an output (`IR-INPUT-DRIVEN`, warning). Verified with ice40-playground's riscv_usb (PicoRV32 and USB on the iCEBreaker: `SB_PLL40_2F_PAD`, `SB_IO`, `SB_SPRAM256KA`, `SB_SPI`, `SB_LEDDA_IP`).

Designs built with yosys/nextpnr from a Makefile have no project file. An OpenCDC project lists the Makefile's sources and the `.lpf` (verified with a ZX Spectrum on the ULX3S). The `.pcf` reader imports `set_frequency <net> <MHz>` and skips placement commands such as `set_io`. The `--pre-pack` Python reader imports standalone top-level `ctx.addClock("<net>", <MHz>)` calls, including calls split across multiple lines. Calls in conditional blocks or other expressions and calls with nonliteral values require review. Other Python statements are counted in a `CON-NEXTPNR-IGNORED` note. Net names are Yosys' (`uart_i.sys_clk_i`, `.` between levels) and identify physical nets. A net that only passes a port on uses the port's clock. A net driven by a divider or PLL model keeps its derived clock (`CON-NEXTPNR-DERIVED`), as verified with the CSI-2 receiver on the iCEBreaker. The internal oscillators (`OSCH`, `OSCG`, `SB_HFOSC`, `SB_LFOSC`, Gowin `OSC`) are clocks of their own with their nominal frequency.

nextpnr clock targets are literal names. A numeric bit index selects the declared bit. An unresolved name or a name that reaches multiple distinct physical nets is reported for review.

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

Within each VHDL design unit, `work` resolves to the logical library assigned to that unit's source. A package body reached from another library resolves its own `work` references in its local library.

`parameters` overrides generics (VHDL) or parameters (Verilog) of the top level; values are written in the syntax of the top's language. VHDL and Verilog files can be mixed freely: Verilog can instantiate VHDL entities and VHDL can instantiate Verilog modules (as a component or with `entity work.name`), nested to any depth. Explicit port names are matched case-insensitively across the border, and explicit port width differences follow the Verilog rule. When a Verilog instance omits a VHDL input or leaves it open, OpenCDC evaluates the declared static default using the instance's generics. SystemVerilog `.*` looks up each remaining VHDL port by its exact declared name in the instance's scope. Implicit actuals must match the formal width. A port with no same-name actual needs an explicit association or a declared input default. A VHDL record port connects to a SystemVerilog packed struct (first field = most significant bits, as in both languages), and VHDL can associate fields, elements and slices of a Verilog port separately (`i.hdr.len => x`, `d(0 to 3) => y`). Black boxes are reported as `IR-UNRESOLVED-INSTANCE`.

A VHDL basic identifier must match a **unique** Verilog definition after ignoring case. If both `Cap` and `cap` are loaded, a VHDL instance of `Cap` reports `FE-MIXED-AMBIGUOUS` at the instance, with both declaration locations. Use a uniquely named Verilog wrapper that instantiates the intended module by its exact name, or load just the intended definition. A VHDL entity that already binds locally takes precedence. Unused names and Verilog-to-Verilog calls do not trigger this error.

Direct positional generic maps through `entity work.name` use the declared Verilog parameter order and preserve case-sensitive names. For a module with parameters `P` and `p`, `generic map (1, open)` overrides `P`, while `generic map (open, 1)` overrides `p`. Their implementations are elaborated independently. A named generic must match a unique parameter ignoring case, even when its actual is `open`. Component generic maps bind through the component's VHDL formal names.

The same uniqueness rule applies when a VHDL name selects a Verilog port or a packed struct field. With outputs `Q` and `q`, the association `q => result` reports both port locations. A field conflict lists the candidate bit offsets. A positional connection to a VHDL component still uses the component formal name to find the Verilog port, as does an omitted component input with a default. Direct positional connections through `entity work.name` use the Verilog declaration order and remain valid.

Explicit connections from VHDL outputs require writable SystemVerilog targets, such as signals, constant slices, or concatenations of these targets. A wider Verilog target receives zero padding for logic vectors and packed records. A signed VHDL output extends its own sign bit before parent net resolution. A narrower target receives the low-order bits. Bidirectional ports require net targets of the same width. VHDL outputs connected to Verilog nets take part in the bit-level driver check after binding. Conflicting drivers on ordinary nets report `IR-MULTIDRIVER`. Explicitly resolved internal nets retain their contributions. A constant high-impedance fallback yields on bits driven by a bound output.

Explicit integral SystemVerilog inputs to VHDL use the width after applying the instance's generics. Wider formals provide the assignment width for arithmetic and for the fill literals `'0`, `'1`, `'x` and `'z`. Sign extension follows the SystemVerilog expression, including any explicit cast.

Untyped SystemVerilog array assignment patterns use the flat packed view of the specialized VHDL input, with indices from width minus one down to zero. Invalid explicit input expressions report `FE-MIXED-PORT` at the connection.

SystemVerilog instances of VHDL entities use one association style for each port or generic list. Repeated named associations are errors, including names that differ only in case. VHDL port maps of Verilog modules may lead with positional associations and connect disjoint slices or fields of a port. Overlaps report both source locations.

Native Verilog and SystemVerilog integral output connections that widen the child value follow assignment sizing. Unsigned outputs zero-extend, and signed outputs extend from the child sign bit before driving the parent net.

When a VHDL port map connects a Verilog output to a wider target, a whole signed port or a signed packed field extends its sign bit. Unsigned ports and explicit bit or slice selections zero-extend. Narrower targets receive the low-order bits. Bidirectional connections require equal widths.

Native VHDL generic and port maps place positional associations before named ones. Disjoint slices and record fields can be associated separately. Duplicate whole associations and overlapping parts, including parts associated to `open`, report both locations.

Explicit binary VHDL signal initializers supply constant values for bits with verified driver coverage and no runtime driver. Field and slice assignments, including child outputs, keep their own dependencies. Bits without a known initializer retain undriven diagnostics when read by clocked logic.

The VHDL frontend models a leading `wait until` on a recognized clock edge without a timeout or explicit sensitivity list. It also models an unconditional terminal `wait on` in a combinational process. An unsupported wait produces a source diagnostic and blocks Strict CDC. Simulation code can be excluded from analysis with `-- synthesis translate_off` and `-- synthesis translate_on`.

Composite generic associations evaluate each actual against its selected subtype. Explicitly open parts use the declared default. Individual associations can constrain a one-dimensional unconstrained array, and its inferred bounds are used when elaborating the selected architecture.

For native VHDL component instances, generic actuals are evaluated in the caller and defaults in the component declaration's scope, with earlier local generics available. Default binding passes local generics to entity formals by name. Entity-only generics use their entity defaults.

Entity and component generics can bind VHDL functions and procedures by a conforming profile, including selected names, signatures, and supported predefined operators. A named default is resolved in its declaration context. A box default resolves a same-name subprogram at the association site. Calls keep the generic declaration's parameter names and defaults while using the actual subprogram's implementation and subtypes. Captures of runtime storage from another VHDL instance, attribute actuals, and overloaded generic formal names are reported as unsupported RTL.

VHDL library and local package instantiations bind constants, types, subprograms, and package actuals. Generic maps use the instantiation scope, and the specialized declarations and body use the template's scope and library. A formal generic package can accept any instance of the specified template with `generic map (<>)`, or require matching actuals with an explicit map or `generic map (default)`.

VHDL block headers bind constant, type, subprogram and package generics. Explicit actuals use the enclosing scope. Defaults can use earlier block generics, and the block's declarations and concurrent statements use the bound interface.

Blocks connect `in`, `out`, `buffer`, and `inout` ports. Input associations can use expressions and declared defaults. Named slices and record fields use the formal scope, and whole-array actuals can constrain an unconstrained port. Block inputs are read-only. A connected `inout` shares the actual's signal storage. `linkage` ports are reported as unsupported RTL.

A Boolean block condition defines a read-only `GUARD` signal scoped to the block. Concurrent assignments with `guarded` use the visible Boolean signal `GUARD` to enable transfers to ordinary signals. Dynamic guards hold the previous value when false. Guarded `bus` and `register` signals require driver disconnection and are reported as unsupported RTL. Event-based guard expressions also produce an unsupported RTL diagnostic.

Default component binding checks for a unique same-named entity imported by a `use` clause, then checks the library of the component declaration. For generated synthesis HDL, the fallback binds a single matching entity across the loaded libraries. Multiple fallback candidates leave the component unresolved.

Local VHDL configuration specifications can select an entity and architecture for named component instances, `all`, or `others` in their declarative scope. An explicit binding generic map can use the instance's component generics and static expressions visible at the specification. Omitted entity generics and explicit `open` actuals use the entity defaults. An explicit binding port map connects the selected entity's ports to the component interface, including renamed ports, static parts and bit-preserving array type conversions. Instance port associations and component defaults are applied before the binding map. Each component port must be fully covered by the binding. Additional entity inputs can take values from the specification's scope or their declared defaults. `use open` leaves the instance unresolved.

A VHDL configuration declaration can be selected as the project top (for example, `"top": "work.production"`), directly instantiated, or referenced in a component binding with `use configuration`. Its named architecture and nested component, block and generate configurations determine the analyzed hierarchy. The entity name remains the root name for HDL and constraint paths.

An incremental binding can replace static generic actuals, including selected parts, and connect entity ports or port parts left open by the primary binding. Actuals in each map are evaluated in that map's scope. Attempts to reconnect a port or change the primary entity, architecture or named configuration are errors. Incremental subprogram and package actuals are reported as unsupported RTL.

Type generics on native entities and components require a subtype actual. Named types, subtype attributes, and inline scalar ranges or array constraints bind to the selected subtype. Each declared subtype retains its identity when instances share an elaborated body.

Native VHDL input associations check that individually mapped parts cover the entire input. An omitted input or a part explicitly associated to `open` requires a declared default. Connected bits keep their actual values, and open bits use the corresponding part of the default.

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

**File → New Project…** and **Edit Project…** (Ctrl+E) open the project settings for sources in compilation order with their VHDL libraries, constraints and their optional module scopes, waivers, IP repositories, top parameters and generics, defines, include directories, and analysis options. Saving from the editor runs analysis. **Save Project As…** writes the current settings to the chosen project file.

On macOS, new projects and vendor imports saved as OpenCDC projects default to `.ocdc`, which Finder can open with OpenCDC. **Save Project As…** keeps the current filename in its suggestion when an OpenCDC project already has a file. You can also type a `.ocdc.json` filename. Both extensions use the same JSON format, with relative paths interpreted from the project file.

On macOS, an analysis that stops before CDC opens **Messages** at the first error when one is available. If a project file cannot be opened, the status bar identifies the failed file and indicates when the previous results are still displayed.

HDL input errors identify the source path in the diagnostic location. A missing path reports `FE-FILE-NOT-FOUND`. A directory supplied as an HDL file or a system error while resolving or reading a source reports `FE-FILE-READ`.

On macOS, **Edit → Find in Source…** (⌘F) searches for literal text in the displayed file. Use Return or Shift+Return to move between matches, **Match case** for exact capitalization, and Escape to return to the source.

Use **Go → Previous Source Location** (⌘[) and **Next Source Location** (⌘]) to revisit source jumps within the current macOS project. A failed jump reports the missing file in the status bar and keeps the displayed source available. Navigation checks the file on disk even when it is already displayed. If its content changed, history opens the current text without highlighting the saved line. Run analysis again after editing sources to update report line numbers.

In the macOS **CDC Paths** details, **Show in Hierarchy** selects the source or destination instance. When a grouped reset reaches several instances, **Choose destination instance…** opens a filterable list of every destination instance in the group.

Opening a rule violation or related path outside the current macOS **CDC Paths** filter displays that path on its own. Select **Back to filtered paths** to restore the previous filters and selection.

When the loaded project is rerun, macOS **CDC Paths** restores clocks by name and instances by hierarchical path. It keeps a clock-pair filter while the same direction and relation is present. A crossing is reselected when its verified fingerprint uniquely matches both results and the path passes the restored filters. Any temporary single-path review ends when the new result arrives.

On rerun, macOS **Rule Violations** restores an available clock filter and reselects the same rule on a uniquely matched crossing. If the prior hit is unavailable, ambiguous, or hidden by the active filters, select a row before editing a waiver.

On rerun, macOS **Output Ports** uses a unique, verified fingerprint to restore the selected crossing within the current waiver filter. Double-click it to open the updated constraint line. When the prior crossing cannot be restored, select an output before adding a waiver.

On rerun, macOS **Waivers** keeps the selected waiver when its ID, resolved file and saved definition still match and it passes the current state filter. If the definition changes or is removed, select a row before editing or removing a waiver.

When a path is analyzed with a different relation from its clock pair, the macOS path details show both relations. They list applied timing exceptions with their full constraint locations and link unresolved endpoint exceptions to the original source line.

In the macOS path and rule views, **Confirmed exception coverage** includes crossings whose dependencies are jointly covered by several timing exceptions. Use **Unresolved endpoint exception** to find crossings with endpoint coverage still to verify.

On macOS, **File → Open Recent** lists up to ten successfully opened or saved projects. Select a project to reopen it and run analysis. The history and any selected Gowin netlists are stored in local preferences. Use **Clear Recent Projects** to remove the history.

On macOS, drag one OpenCDC or supported vendor project file from Finder onto the source pane to open it and run analysis. Drops are available when analysis and report export are idle. Use **File → Open Gowin Project with Netlists…** to choose replacement Gowin netlists.

Opening a project on macOS uses the background loader. An open that fails or is cancelled during loading keeps the current project and its results. Successfully loaded projects are added to **Open Recent**.

The macOS clock diagram shows an amber **Incomplete analysis coverage** notice when CDC results are unavailable or analysis leaves unsupported RTL, unresolved registers, skipped connections or cut combinational loops. The notice uses project-wide counts and stays visible in Clock Tree, CDC Flows and Family Overview, including empty filtered views. In a narrow dock it expands to show every wrapped line and the Report link. Select an individual coverage count to open its skipped connections, unresolved registers or Report section directly. Skipped Connections supports case-insensitive literal search across its displayed columns, combined with the selected scope and driver evidence filters. Its macOS search rebuilds the row mapping in one pass for large result changes; see the [local scale measurements](docs/progress/stage-macos-skipped-search-performance.md). The count shows matching rows within those filters; clear the search to restore the full current scope. Selecting a skipped connection shows its missing endpoint and available clock-trace reason in a copyable plain-text detail area; the CSV coverage note retains the same endpoint reason. In Skipped Connections opened from a clock review, **Back to clock diagram** reveals the existing diagram with its search, mode, pan and zoom intact. Choosing **Locate clock** ends that return action and navigates to the selected connection’s clock; a new analysis clears old return actions. **Review unchecked scope in Report** opens the full overview. Standalone clock SVG exports include an amber footer with the same project-wide coverage counts. The footer expands the canvas without moving the diagram. Offline direction reports also show the coverage summary in the header and each SVG page. Single-direction downloads, reciprocal comparisons and their downloaded SVGs retain the same project-wide counts.

Offline direction reports identify the project name, selected top, analysis start time and OpenCDC version. Single-direction and comparison SVG downloads include that information in their visible caption. The values come from the captured analysis result. An unavailable time is labelled explicitly. Desktop standalone clock SVGs show the same analysis origin below the diagram. A neutral footer identifies results with no coverage gaps, while diagrams with gaps retain their amber warning and add the origin.

On macOS, **File → Open Project from Folder…** first asks you to choose the engineering folder in the system picker, then select the project file. This provides an explicit folder-selection route when a project can be opened but access to its file lists or HDL dependencies is pending. Cancelling either picker keeps the current project and results. Access to dependencies outside the selected folder or denied by system policy may still require separate approval.

When reading an OpenCDC project or nested `.f` list takes longer than one second, the macOS status bar identifies the file. Check for a folder access prompt. **Cancel** lets you return to the previous project and retry while macOS finishes the pending read. Closing the window also stops waiting. OpenCDC discards late data from cancelled loads. Cancellation also interrupts parsing of loaded file lists and project JSON before partial configuration can be published. If macOS denies access, check **System Settings → Privacy & Security → Files and Folders** for the relevant folder.

On macOS, **Analysis → Run** (F5) rereads the open OpenCDC manifest and its nested Verilog file lists before analysis. A changed manifest or file list expansion replaces the previous configuration and clears its results. If a required file cannot be read, the Messages view shows the load error. Fix the file and run analysis again.

Run also reimports projects opened from vendor files. It follows the original Quartus project entry and keeps any explicitly selected Gowin netlists. After you edit an imported configuration in the desktop project editor, Run uses that edited configuration. **Save Project As** gives it an independent OpenCDC manifest.

The project reload runs in the background. You can browse the previous result while it runs. **Cancel** stops the rerun after the current loader call returns. Closing the window waits for the same background operation to finish.

During a macOS rerun, the status bar and **Report** identify any previous result being displayed. **Cancel** shows that the worker is stopping. If cancellation retains an earlier result, the report keeps its run timestamp and the Strict CDC badge labels the verdict as previous.

You can browse and filter retained results while a macOS analysis runs. Report and schematic exports and waiver edits become available again when the worker stops and the selected result is eligible.

On macOS, the first analysis opens the schematic for the selected rule violation. Clicking a different violation, moving with the arrow keys, or changing its filters updates the schematic while keeping the violation list open. An empty violation filter clears the drawing and disables schematic export. Returning to the violation tab or reopening its floating panel also restores the matching schematic. Reanalysis preserves the active review panel and path selection.

Reset chains may have internal readers before their final delay stage once the reader has at least `max(2, minSyncStages)` samples and uses the same clock and edge. Asynchronous reset wiring at that branch must be direct (an inverter is allowed). Earlier readers, foreign clocks/edges and combinational reset branches remain failures. Results include bounded examples of the actual reader register, pin and observed reset bit. Strict CDC policy 285 records this distinction; the full recognized chain remains intact.

Internal reset-reader examples are also drawn as register-input dependencies in the selected schematic and SVG. Their boxes show the actual target clock/edge and source bit; dashed links identify the input pin and sample count, including logic or inversion when present. Double-click a reader to open its implementation in the source. The diagram initially keeps the used branch readable; **Fit** shows the entire graph. Only the selected reset bit chain's bounded examples are shown, with a notice when further examples were omitted.

The selected synchronizer schematic shows the full chain and marks the earliest register bit that feeds a top-level output. **After 1 stage** and **after 2 stages** indicate where the output branches off. For both data and reset chains, the diagram shows up to eight output bits fed by that same register bit and flags any additional outputs. Double-click an output to open its declaration.

Each output label describes its dependency on the marked bit. **Direct output** includes aliases and double inversion. **Inverted output** indicates reversed polarity. **Output via logic** indicates a combinational dependency, such as an XOR or a multiplexer. Path details and HTML retain these labels, the sample count, the configured minimum and the recognized chain length even when diagrams are omitted. OpenCDC does not infer an external receiving clock or verify external timing from these connections.

In **CDC Paths**, type a port name or a bit such as `taps[0]` to find paths through the earliest observed register bit. The search treats brackets literally, ignores case and includes outputs beyond the eight shown in the diagram. **First matching output outside diagram** links to the declaration of the first omitted match. Use a more specific name to narrow it down. A port fed only by a later stage is outside this search scope. Clearing the text restores all paths allowed by the other filters.

On macOS, schematic PNG export uses up to twice the scene resolution and scales large drawings to fit within 32,760 pixels per side and 32 million pixels total. SVG export is available for vector drawings.

On macOS, the **File** menu exports HTML, JSON, CSV and suggested SDC in the background. The schematic toolbar also writes SVG and encodes and writes PNG in the background. You can review other paths while the selected schematic is being saved. Closing the window waits for the export to finish. If the export fails, the window stays open and **Messages** shows the error. The JSON report uses the CLI result format and includes the Strict CDC verdict, policy version and blocker counts.

On macOS, closing the desktop saves the window position, size, panel visibility and docking layout in local preferences. The next launch restores that layout.

**View → Restore Default Panel Layout** returns the panels and toolbar to their default arrangement. Close the window normally to keep the reset layout for the next launch.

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

macOS 宽复位链采用保持原始读取次序的源位区间查询，减少逐位重复扫描；严格判定保持策略 285。64,000 位三拍生成设计的本机三次总耗时中位数为 6.48 → 0.17 秒，具体规模、内存与范围见 [性能记录](docs/progress/stage-macos-reset-consumer-index.md)。

Strict CDC 策略 286 核对复位链的同步装入控制，拦截第二级同步置位提前释放的漏报，保留同步清零延迟释放对照；不确定装入值保留审查。Verilog/VHDL、打包位及独立时序对照见 [阶段记录](docs/progress/stage-macos-reset-stage-controls.md)。

Strict CDC 策略 287 接受已证明整字同步装入与正常数据等价的下一拍控制，消除重复计算第一拍扇出的误报；保留部分证明、真实旁路和第一拍输出的失败判定。事实按寄存器缓存，实际控制连线及等价说明仍进入结果。详见 [阶段记录](docs/progress/stage-macos-reset-equivalent-controls.md)。

macOS 原理图将已证明等价的同步控制直接接回实际同步级，标记 Same data / SRST = D，避免重复寄存器图形造成采样级数误读。短等价链优先完整显示输入至输出，详细源位和逻辑信息保留在悬浮说明与 SVG。见 [阶段记录](docs/progress/stage-macos-equivalent-control-schematic.md)。

Strict CDC 策略 288 将复位链识别范围扩展到 64 级，工程最低级数仍为 1–8。结果分别保留实际链长、输出采样数和最低要求，检查长链后部的同步装入旁路。存在第 65 级直接延续时，明确列出首个未检查寄存器，严格模式继续阻断；恰好 64 级的完整链不会误报上限。长链原理图优先保持输出或识别末端可读，Fit 和 SVG 保留全图。见 [阶段记录](docs/progress/stage-macos-reset-recognition-depth.md)。

Strict CDC 策略 289 也将数据链识别扩展至 64 拍，最低级数仍为 1–8。长链末端的输出采样数和同步使能来源可被正确识别，协议稳定时间仍需审查。存在第 65 拍直接延续时明确标出未检查范围，严格模式阻断；第一拍输出独立审查与常量折叠对照保留。见 [数据链深度阶段记录](docs/progress/stage-macos-data-recognition-depth.md)。

macOS 路径详情、悬浮提示、HTML 和 CLI 优先列出实际审查原因：识别上限显示最后已检查位与首个未检查位，单拍输出保留独立提示。规则检查用清楚的文字说明，不再在审查提示旁显示绿色 safe 判定；JSON/CSV 和严格策略 289 保持一致。见 [审查原因阶段记录](docs/progress/stage-macos-review-reasons.md)。


macOS 路径详情中的识别边界提供源码定位：数据链与复位链分别显示最后已检查级、首个未检查级，点击旁边的文件位置可核查实际寄存器。缺少位置时明确标注，未检查范围继续阻断严格验收。见[阶段记录](docs/progress/stage-macos-recognition-source-navigation.md)。


Strict CDC 策略 290 补齐重定时有效信号控制同步清零、数据常量选择及 AND 掩码时的限定数据识别。源数据稳定时间仍需审查；公共复位不能代替有效协议，局部掩码及数据旁路继续阻断。见[阶段记录](docs/progress/stage-macos-retimed-qualifier.md)。


Strict CDC 策略 291 校验限定信号的采样时钟与实际数据捕获时钟的兼容关系。同步到第三个独立时钟、未知关系或不兼容混合时钟的有效信号不能保护该数据路径；已知派生同步关系继续识别，协议稳定时间仍需审查。见[阶段记录](docs/progress/stage-macos-qualifier-capture-clock.md)。

macOS 原理图新增实际限定控制证据：显示额外控制寄存器、物理抽头与真实采样时钟，区分直接连接和经过逻辑的输入依赖；报告保留逐位证据及展示截断提示。Strict CDC 策略仍为 291。见[阶段记录](docs/progress/stage-macos-qualifier-control-evidence.md)。

macOS 在同一输入路径仍等待系统读取时，重复打开/取消不会叠加同路径的后台读取；旧请求完成后重新打开，不复用旧内容。Desktop 初次读取等待仍未根治。见[阶段记录](docs/progress/stage-macos-pending-read-retry.md)。

macOS 明确选择文件夹后可重新读取当前文件，不再被旧系统调用阻止；旧调用仍占用四个读取名额。1211 项 CTest 分组覆盖及实际 DMG 恢复验证通过；Desktop 原生暖打开仍可等待，623e3f1 仅作候选包，不替换 Latest。见[文件夹恢复验证记录](docs/progress/stage-macos-folder-recovery-fresh-read.md)。
