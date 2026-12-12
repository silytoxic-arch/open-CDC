# macOS Vivado 转义标识符

以本地提交 `ab53c76` 和 Strict CDC 策略 163 为基线。Verilog 生成网表可以用反斜杠及后续空白定界一个标识符。Vivado 通常用标识符本身匹配 `NAME` 和 `PARENT`。macOS 的单元、引脚、网络查询及作用域查找现在能使用这样的名称。通配和正则选择保留原始层次对象及位身份。标识符内部的斜杠仍作为名称内容处理，跨层级选择需要实际实例边界。报告的路径身份和源码导航继续使用原有中间表示。

## 原始工程和网表

CSI2Rx 固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937`，顶层 `ov13850_demo`，器件 `xc7k325tffg900-2`，板级工程为 Genesys 2 的 OV13850 相机示例。用户源代码使用 MIT 许可，Xilinx 生成文件遵循上游单独说明。验证使用原始 Vivado 工程导出 OpenCDC 清单，在本地副本中将 MIG 7 系列 4.0 的 `ddr3_if.xci` 替换为同目录的原始 `ddr3_if_sim_netlist.v`，保留板级 XDC 和 MIG XDC。以 `--blackbox-unknown --require-clean` 分析。默认直接导入 `.xpr` 时仍使用 XCI 接口模型。[上游许可说明](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/LICENSE.notes) · [原始 MIG XDC](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/examples/ov13850_demo/ov13850_demo.srcs/constrs_1/imports/constraints/ddr3_if.xdc#L437-L450)

```sh
opencdc analyze ov13850-netlist.ocdc.json --blackbox-unknown --require-clean --quiet --json report.json --suggest-sdc suggested.sdc
```

| MIG XDC 行 | 候选的约束结果 |
|---|---|
| 437、439 | 6 周期 setup 和 5 周期 hold 分别匹配同一发射寄存器及 32 个 ISERDES 实例 |
| 446、450 | 两条温度监控选择器匹配实际寄存器，分别报告 20 ns 最大延时 |
| 441、443、444 | PHASER 原语及其引脚继续报告未命中，独立的 PHY 功能和时钟行为待建模 |

网表对照确认全部 CDC 路径及规则结果一致。两版各有 218 条跨域，12 条已同步。分析警告从 152 条降至 145 条，未命中约束诊断从 17 条降至 8 条。两版建议 SDC 逐字节一致，Strict CDC 均以退出码 5 阻断，保留其余未解析寄存器、未建模 RTL、缺少时钟域和未核验跨域的证据。7 系列 PHY 的相移及 DQS 校准行为仍需独立证据。[AMD UG586](https://docs.amd.com/r/en-US/ug586_7Series_MIS/Overall-PHY-Architecture)

## 回归

专项用例核对 `NAME` 和 `PARENT` 过滤、完整路径、引脚和向量位、作用域内通配与正则查询、原始对象身份，以及含斜杠的单个标识符。基线漏掉部分查询。候选匹配完整范围，测试中的未知跨域继续报告。

129 项专项 CTest 和 992 项完整 CTest 全部通过。 对照 109 个固定的 SystemVerilog 和 VHDL 工程配置，除策略编号外，比较的报告字段、CDC 路径、Strict CDC 判定、退出码及建议 SDC 一致。两版各报告 2,856 条 `CDC-UNDRIVEN`。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误。应用版本 0.96.1，Strict CDC 策略 164。

DMG 和 TGZ 均通过签名、arm64 架构、系统 Tcl 依赖、原生 Cocoa 报告验收及完整 CLI Strict CDC 测试。DMG 完整性和两个构建包的 SHA-256 校验均通过。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-escaped-names-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-escaped-names-packages"
```
