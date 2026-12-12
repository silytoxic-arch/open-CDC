# macOS MIG DDR3 DQ 读数据追踪

以本地提交 `8e3b772` 和 Strict CDC 策略 167 为基线。macOS 分析显式导入的 7 系列 MIG Verilog 网表时，`IOBUF_DCIEN` 模型保留单端 DQ 引脚的输入、三态输出和接收关闭条件。`IDELAYE2_FINEDELAY` 模型保留被选中的 `IDATAIN` 或 `DATAIN` 数据来源、静态极性及固定粗调值。端接、动态调节和 DQ 与 DQS 的采样裕量保留为 Strict CDC 核验项。 [AMD UG953 的 7 系列 DQ 缓冲](https://docs.amd.com/r/2022.2-English/ug953-vivado-7series-libraries/IOBUF_DCIEN) · [Xilinx UNISIM 的细延时接口声明](https://www.hep.ucl.ac.uk/~warren/upgrade/HTMLExport/unisim/unisim_VCOMP_vhdContentFrame0.htm) · [AMD UG586 的读通道校准](https://docs.amd.com/r/en-US/ug586_7Series_MIS/Implementation-Details)

## 原始工程

CSI2Rx 固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937`，顶层 `ov13850_demo`，器件 `xc7k325tffg900-2`。使用导出的 Vivado 工程清单，在本地将 MIG 7 系列 4.0 的 `ddr3_if.xci` 换成同目录的 `ddr3_if_sim_netlist.v`。板级和 MIG XDC 均沿用原始文件。网表中的 32 个 DQ 缓冲使用 `SIM_DEVICE="7SERIES"` 和 `USE_IBUFDISABLE="TRUE"`，细延时单元使用 `DELAY_SRC="IDATAIN"`、`FINEDELAY="ADD_DLY"` 和 `IDELAY_TYPE="VARIABLE"`。 [上游许可说明](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/LICENSE.notes) · [原始 MIG XDC](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/examples/ov13850_demo/ov13850_demo.srcs/constrs_1/imports/constraints/ddr3_if.xdc)

```sh
opencdc analyze ov13850-netlist.ocdc.json --blackbox-unknown --require-clean --quiet --json report.json --suggest-sdc suggested.sdc
```

32 条无源时钟依赖现从板级 `ddr3_dq` 输入追踪到反串行器，继续列入缺少源域的清单。32 条输出三态控制和 32 条接收关闭控制进入 CDC 报告，关系均为未知，保留人工复核。原有 250 条路径的指纹、时钟对和判定一致，12 条路径保持已同步。原有 XDC 路径例外、最大延时及多周期报告一致，建议 SDC 逐字节一致。

| 对照项 | 策略 167 | 策略 168 |
|---|---:|---:|
| CDC 路径 | 250 | 314 |
| 时钟关系未知、需要复核的路径 | 224 | 288 |
| 未知模块诊断 | 82 | 18 |
| 需要核验的原语接口诊断 | 14 | 78 |
| 分析警告 | 135 | 135 |

两版均以退出码 5 阻断。剩余未知模块涉及输入和输出 FIFO、差分 DQS 缓冲以及 `PHASER_REF`。

## 回归

专项 CLI 用例覆盖板级输入与内部 fabric 输入的选择、7 系列接收关闭、不同采样时钟，以及校准输入不被当成数据源。基线将两个实例作为未知模块，候选报告实际连线和具体原语核验项。

156 项专项 CTest 和 992 项完整 CTest 全部通过。

109 个固定的 SystemVerilog 和 VHDL 标准工程配置的 CDC 路径、验收判定、退出码、建议 SDC 和比较的报告字段一致，策略编号随版本更新。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误。应用版本为 0.96.1，Strict CDC 策略为 168。

DMG 和 TGZ 分别通过包完整性、签名、arm64 架构、系统 Tcl 链接、Cocoa 报告与诊断定位、完整 CLI Strict CDC 验收和 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-mig-dq-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-mig-dq-packages"
```
