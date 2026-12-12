# macOS MIG DDR3 ODDR 控制引脚下拉

基线为本地提交 `2b019f9` 和 Strict CDC 策略 171。本阶段升级至策略 172。AMD 的 7 系列 UNISIM 模型在 `ODDR.R` 与 `ODDR.S` 上各提供一个低电平下拉。OpenCDC 在追踪内置 `ODDR` 模型的这两个输入时，沿端口和连线追到实际驱动。终点是断开的 Verilog `wire` 或 `tri`、省略的输入绑定，或静态高阻 `Z` 时，这个输入取低电平。已有的驱动、未知值和同一网络在其他逻辑中的读取仍参与分析。数据、使能和时钟输入分别按原有模型处理。 [Xilinx UNISIM 的 ODDR 实现](https://github.com/Xilinx/XilinxUnisimLibrary/blob/master/verilog/src/unisims/ODDR.v#L43-L70)

本模型用于结构依赖分析。双沿输出波形、`DDR_CLK_EDGE` 的边沿差异、异步 `SRTYPE` 和通用 Verilog 驱动强度解析属于后续建模范围。 [AMD UG953 的 ODDR 接口与时序模式](https://docs.amd.com/r/en-US/ug953-vivado-7series-libraries/ODDR)

## 原始工程

CSI2Rx 固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937`，顶层 `ov13850_demo`，器件 `xc7k325tffg900-2`。在 Vivado 导出的工程清单中使用 MIG 7 系列 4.0 随工程提供的 `ddr3_if_sim_netlist.v` 代替 `ddr3_if.xci`，保留原始板级和 MIG XDC。四个 DDR 槽位各有一个 DQS `ODDR.S` 和一个 DQS 三态控制 `ODDR.R` 使用无驱动连线。DDR 时钟的另一个 `ODDR.S` 同样悬空。 [上游许可说明](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/LICENSE.notes) · [原始 Vivado MIG 仿真网表](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/examples/ov13850_demo/ov13850_demo.srcs/sources_1/ip/ddr3_if_1/ddr3_if_sim_netlist.v)

```sh
opencdc analyze ov13850-netlist.ocdc.json --require-clean --quiet --json report.json --suggest-sdc suggested.sdc
```

`CDC-UNDRIVEN` 由 11 条降至 2 条，剩余项来自输入和输出帧缓冲的 `oc_mem_b{0}`。两份 XCI 均配置为 `Simple_Dual_Port_RAM`，两条告警指向 OpenCDC 生成的 IP 模型。总警告由 135 条降至 126 条。346 条 CDC 路径的时钟关系、状态、指纹和时序例外一致。32 条路径和 16 个跳过连接的 ODDR 源码位置随内置模型更新。时钟分析和建议 SDC 一致。96 条原语行为核验、28 条待核验时钟诊断和 320 条未知时钟关系跨域仍列在报告中。两版严格验收均以退出码 5 阻断。

## 回归

CLI 专项用例覆盖显式高阻、省略的输入和经过父级别名的悬空复位。基线报告三条未驱动告警并以退出码 5 阻断，候选通过严格验收。负对照检查两个已驱动控制输入的跨域、名称类似生成网表占位项的数据输入、被普通逻辑同时读取的悬空线，以及没有赋值的变量。

156 项专项 CTest 和 992 项完整 CTest 全部通过。109 个固定 SystemVerilog 和 VHDL 工程配置的 CDC 路径、验收判定、退出码和建议 SDC 一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。其中 5 个工程的 ODDR 寄存器源码位置随内置模型更新。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误，应用版本为 0.96.1。

DMG 与 TGZ 的交付验证包括原生 arm64、应用签名、系统 Tcl 链接、原生 Cocoa 严格验收、完整 CLI Strict CDC 回归和 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-mig-oddr-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-mig-oddr-packages"
```
