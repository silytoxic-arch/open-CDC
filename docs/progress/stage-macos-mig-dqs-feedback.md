# macOS MIG DDR3 DQS 回环

以本地提交 `f822bed` 和 Strict CDC 策略 168 为基线。macOS 在 MIG Verilog 网表中识别 7 系列 `IOBUFDS_DIFF_OUT_DCIEN`。两根板级引脚按 `TM` 和 `TS` 独立三态驱动。分析保留有效差分对的互补接收、浮空偏置、输入关闭和本地写选通回环。端接、模拟相位和实现后的采样裕量仍需核验。 [AMD UG953 的差分缓冲](https://docs.amd.com/r/2021.2-English/ug953-vivado-7series-libraries/IOBUFDS_DIFF_OUT_DCIEN) · [Xilinx UNISIM 接口与数字行为](https://github.com/Xilinx/XilinxUnisimLibrary/blob/master/verilog/src/unisims/IOBUFDS_DIFF_OUT_DCIEN.v#L39-L180) · [AMD UG586 相位检测器](https://docs.amd.com/r/en-US/ug586_7Series_MIS/Phase-Detector)

## 原始工程

CSI2Rx 固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937`，顶层 `ov13850_demo`，器件 `xc7k325tffg900-2`。使用导出的 Vivado 工程清单，在本地将 MIG 7 系列 4.0 的 `ddr3_if.xci` 换成同目录的 `ddr3_if_sim_netlist.v`，保留板级和 MIG XDC。四个差分 DQS 缓冲都使用 `SIM_DEVICE="7SERIES"`、`DQS_BIAS="TRUE"` 和 `USE_IBUFDISABLE="FALSE"`。其 `O` 通过 `mem_dqs_in` 接入本组 `PHASER_IN_PHY/PHASEREFCLK`，`OB` 接入由 `mmcm_ps_clk` 采样的相位检测 `IDDR`。 [上游许可说明](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/LICENSE.notes) · [原始 MIG XDC](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/examples/ov13850_demo/ov13850_demo.srcs/constrs_1/imports/constraints/ddr3_if.xdc)

```sh
opencdc analyze ov13850-netlist.ocdc.json --blackbox-unknown --require-clean --quiet --json report.json --suggest-sdc suggested.sdc
```

新增 32 条进入相位检测器的跨域，其中写选通数据与三态控制各 16 条，时钟关系均为未知。基线中相位检测器的 8 条无源域依赖止于黑盒输出，候选把它们追踪到板上正负 DQS 输入，各记录 8 条缺源域依赖。原有 314 条路径的指纹、时钟对和判定一致，其中 12 条已同步。路径例外、最大延时和多周期声明一致，建议 SDC 逐字节一致。

| 对照项 | 策略 168 | 策略 169 |
|---|---:|---:|
| CDC 路径 | 314 | 346 |
| 时钟关系未知、需要复核的路径 | 288 | 320 |
| 未知模块诊断 | 18 | 14 |
| 需要核验的原语接口诊断 | 78 | 82 |
| 分析警告 | 135 | 135 |

两版均以退出码 5 阻断。剩余未知模块涉及输入和输出 FIFO 及 `PHASER_REF`，原有 28 个待验证的 PHASER 时钟继续保留。

## 回归

CLI 专项覆盖双引脚接收、写回环、接收关闭，以及两根引脚使用不同三态控制时的依赖。基线只能报告黑盒，候选对每个通路保留真实源和待验证时钟关系。使用 Icarus Verilog 13.0 对实际模型的数字逻辑独立运行 12 个四态用例，核对互补极性、无效差分状态、浮空偏置和不对称三态控制。仿真生成文件只移除分析器专用属性，以绕过该版 Icarus 解析属性的崩溃。

```sh
sed -n '/^module IOBUFDS_DIFF_OUT_DCIEN /,/^endmodule/p' src/frontend/primitives/xilinx_phy_interfaces.v \
    | sed -E 's/\(\* OPENCDC_[^*]*\*\)//g' > /tmp/opencdc-mig-dqs-model.v
iverilog -g2012 -s dqs_tb -o /tmp/opencdc-mig-dqs.vvp /tmp/opencdc-mig-dqs-model.v tests/reference/mig-dqs/dqs_tb.v
vvp /tmp/opencdc-mig-dqs.vvp
```

156 项专项 CTest 和 992 项完整 CTest 全部通过。

109 个固定的 SystemVerilog 和 VHDL 标准工程配置的 CDC 路径、验收判定、退出码、建议 SDC 和比较的报告字段一致，策略编号随版本更新。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误。应用版本为 0.96.1，Strict CDC 策略为 169。

DMG 和 TGZ 均通过包完整性、签名、arm64 架构、系统 Tcl 链接、Cocoa 报告与诊断定位、完整 CLI Strict CDC 验收和 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-mig-dqs-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-mig-dqs-packages"
```
