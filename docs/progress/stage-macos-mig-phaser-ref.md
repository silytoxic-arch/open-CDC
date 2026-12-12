# macOS MIG DDR3 参考 DLL 锁定状态

以本地提交 `4a3120c` 和 Strict CDC 策略 170 为基线。macOS 的 7 系列 `PHASER_REF` 模型保留 `CLKIN`、`RST`、`PWRDWN` 输入和 `LOCKED` 状态输出。`LOCKED` 作为数据和复位源时保留无已知发射时钟的语义。若设计将它接到时钟引脚，分析保留实际信号来源和时序核验诊断，建议 SDC 也仅保留核验提示。参考输入的周期和相位证据不会用于推导锁定状态的时序。 [AMD UG586 时钟架构和 `PHASER_REF` 接口](https://docs.amd.com/api/khub/documents/EaZwTBLEbNkDGX8a7m1u2A/content#page=191) · [AMD UG586 的参考 DLL 到 PHY 控制连线](https://docs.amd.com/api/khub/documents/sKvGp2ja~vkGVCzeiSqtSA/content#page=111)

## 原始工程

CSI2Rx 固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937`，顶层 `ov13850_demo`，器件 `xc7k325tffg900-2`。使用导出的 Vivado 工程清单，在本地以 `ddr3_if_sim_netlist.v` 替换 MIG 7 系列 4.0 的 `ddr3_if.xci`，保留原始板级和 MIG XDC。两处 `PHASER_REF/CLKIN` 接到 `freq_refclk`，源自基础设施 PLL 的 `CLKOUT0`。两处 `LOCKED` 分别驱动本组 `PHY_CONTROL/REFDLLLOCK`，并经组合门参与复位。两处实例均指定 `IS_PWRDWN_INVERTED=0` 和 `IS_RST_INVERTED=0`。 [上游许可说明](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/LICENSE.notes) · [原始 MIG XDC](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/examples/ov13850_demo/ov13850_demo.srcs/constrs_1/imports/constraints/ddr3_if.xdc)

```sh
opencdc analyze ov13850-netlist.ocdc.json --blackbox-unknown --require-clean --quiet --json report.json --suggest-sdc suggested.sdc
```

346 条原有 CDC 路径的时钟关系和判定一致。334 条路径的指纹保持一致。其余 12 条异步复位路径的来源从父级 `ref_dll_lock_w` 网络更新为对应的 `phaser_ref_i.LOCKED`，指纹随物理端点更新。其中 6 条保持已同步、6 条保持潜在风险。原始工程此次对照没有命中豁免。原有时序约束报告和建议 SDC 一致。

该网表的未知模块诊断从 2 条降为 0 条；两处参考 DLL 转入具体的原语行为核验项，原语行为核验项由 94 增至 96。两版均以退出码 5 阻断。其余已记录的警告和 28 条待核验的 PHASER 时钟诊断数量一致。

省略 `--blackbox-unknown` 复测时，基线在前端以退出码 1 报告两处未知 `PHASER_REF`；候选直接生成完整的 346 条路径报告，然后由 Strict CDC 以退出码 5 阻断。原本需要黑盒选项才能完成的工程导入现在可用默认配置执行。

## 回归

CLI 专项测试用 Vivado 引脚查询核对三个输入和一个输出。用例分别将 `LOCKED` 连接到异步复位和采样数据端，及接到触发器时钟端，核对实际来源、未知时序和建议 SDC。基线只给出通用黑盒阻断，候选给出可以定位的原语时序核验项。

195 项专项 CTest 和 992 项完整 CTest 全部通过。

109 个固定的 SystemVerilog 和 VHDL 标准工程配置的 CDC 路径、验收判定、退出码、建议 SDC 和比较的报告字段一致，策略编号随版本更新。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误。应用版本 0.96.1，Strict CDC 策略 171。

DMG 和 TGZ 均通过包完整性、签名、arm64 架构、系统 Tcl 链接、Cocoa 报告与诊断定位、完整 CLI Strict CDC 验收和 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-mig-phaser-ref-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-mig-phaser-ref-packages"
```
