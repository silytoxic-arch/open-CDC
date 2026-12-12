# macOS MIG DDR3 反串行器时钟

以本地提交 `534b22e` 和 Strict CDC 策略 166 为基线。`ISERDESE2` 的并行寄存器在 MIG `MEMORY_DDR3` 配置下由 `CLKDIVP` 驱动，并按 `IS_CLKDIVP_INVERTED` 解析捕获沿。其他模式沿用 `CLKDIV`。`CLKDIVP` 缺失时保留未解析时钟诊断。模型继续依据实际驱动判断时钟关系，PHASER 的校准和周期仍待核验。 [AMD UG953 的 ISERDESE2 引脚说明](https://docs.amd.com/r/2021.2-English/ug953-vivado-7series-libraries/ISERDESE2) · [AMD UG586 的 MIG 读路径时钟](https://docs.amd.com/r/en-US/ug586_7Series_MIS/Read-Path-Input-I/O-Logic-Clock) · [Xilinx UNISIM 的极性属性](https://github.com/Xilinx/XilinxUnisimLibrary/blob/master/verilog/src/unisims/ISERDESE2.v#L66-L82)

## 原始工程

CSI2Rx 固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937`，顶层 `ov13850_demo`，器件 `xc7k325tffg900-2`。使用导出的 Vivado 清单，在本地副本中将 MIG 7 系列 4.0 的 `ddr3_if.xci` 替换为同目录 `ddr3_if_sim_netlist.v`，沿用原始板级和 MIG XDC。四个字节组共 32 个 `ISERDESE2` 实例，均配置 `MEMORY_DDR3`，其 `CLKDIV` 悬空，`CLKDIVP` 接到本组 `PHASER_IN_PHY/ICLKDIV`。 [上游许可说明](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/LICENSE.notes) · [原始 MIG XDC](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/examples/ov13850_demo/ov13850_demo.srcs/constrs_1/imports/constraints/ddr3_if.xdc#L437-L450)

```sh
opencdc analyze ov13850-netlist.ocdc.json --blackbox-unknown --require-clean --quiet --json report.json --suggest-sdc suggested.sdc
```

| 对照项 | 策略 166 | 策略 167 |
|---|---:|---:|
| 时钟未解析的寄存器 | 32 | 0 |
| 因目的域未解析而跳过的连接 | 32 | 0 |
| CDC 路径 | 218 | 250 |
| 时钟关系未知、需要复核的路径 | 192 | 224 |
| 已同步的路径 | 12 | 12 |
| 待核验的 PHASER 时钟 | 24 | 28 |
| 分析警告 | 163 | 135 |

原有 218 条路径的指纹、时钟对和判定一致。新增 32 条路径各对应一个反串行器的移位级到并行级，四组各 8 条。它们由本组 `ICLK` 到 `ICLKDIV`，继续按未知关系进入人工复核。原有 4 条路径例外、4 条多周期声明及 5 ns PHY 复位限值保持原有范围。新增的四条建议 SDC 内容只提示核验实际 `ICLKDIV` 引脚；两个构建均以退出码 5 阻断。

## 回归

专项 CLI 用例覆盖悬空的 `CLKDIV`、两种时钟同时接入时的选用、静态反相和缺少 `CLKDIVP` 时的诊断。基线跳过 DDR3 并行寄存器，候选按真实时钟报告到独立 fabric 域的跨域。

154 项专项 CTest 和 992 项完整 CTest 全部通过。

109 个固定的 SystemVerilog 和 VHDL 工程配置的验收判定、退出码和建议 SDC 一致，均报告 2,856 条 `CDC-UNDRIVEN`。四个涉及 `ISERDESE2` 的标准配置存在嵌入模型源码位置差异。对这四个配置逐项复核后，确认报告中的实际时钟、路径和分析结果一致。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误。应用版本为 0.96.1，Strict CDC 策略为 167。

DMG 和 TGZ 分别通过包完整性、签名、arm64 架构、系统 Tcl 链接、Cocoa 报告与诊断定位、完整 CLI Strict CDC 验收和 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-iserdes-ddr3-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-iserdes-ddr3-packages"
```
