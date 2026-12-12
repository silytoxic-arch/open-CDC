# macOS Xilinx MIG PHASER 接口

以本地提交 `dcd9136` 和 Strict CDC 策略 164 为基线。macOS 在载入实际 Verilog 网表时，识别 `PHASER_IN_PHY` 和 `PHASER_OUT_PHY` 的端口、方向、位宽及配置参数。原语输出以不透明边界参与连线追踪，输入和输出之间的内部依赖留待核验。PHASER 输出作为时钟使用时保留独立诊断和未知周期。真实原语引脚作为时钟来源，已确认连接的父级网络继续提供现有时钟名称。依据 Xilinx 的 UNISIM 接口声明和 UG586 的 PHY 结构说明实现。[PHASER_IN_PHY 接口](https://github.com/Xilinx/XilinxUnisimLibrary/blob/master/verilog/src/unisims/PHASER_IN_PHY.v#L65-L114) · [PHASER_OUT_PHY 接口](https://github.com/Xilinx/XilinxUnisimLibrary/blob/master/verilog/src/unisims/PHASER_OUT_PHY.v#L54-L141) · [AMD UG586](https://docs.amd.com/r/en-US/ug586_7Series_MIS/Overall-PHY-Architecture)

`get_pins -of_objects` 可按实际声明的方向筛选实例引脚。Strict CDC 在 `unmodeled-primitive-behavior` 下列出接口模型的网表源码位置。建议 SDC 将这些输出的周期、生成时钟及异步时钟组留待复核。校准状态、相位关系和时序余量仍需要实现后的验证。

## 原始工程

CSI2Rx 固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937`，顶层 `ov13850_demo`，器件 `xc7k325tffg900-2`。用户代码使用 MIT 许可，Xilinx 生成文件遵循上游单独说明。使用导出的 Vivado 工程清单，并在本地副本中将该 MIG 7 系列 4.0 的 `ddr3_if.xci` 换为同目录生成网表 `ddr3_if_sim_netlist.v`。保留原始板级和 MIG XDC，启用黑盒识别以保留检查其余未建模原语的诊断。[上游许可说明](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/LICENSE.notes) · [原始 MIG XDC](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/examples/ov13850_demo/ov13850_demo.srcs/constrs_1/imports/constraints/ddr3_if.xdc#L437-L450)

```sh
opencdc analyze ov13850-netlist.ocdc.json --blackbox-unknown --require-clean --quiet --json report.json --suggest-sdc suggested.sdc
```

| MIG XDC 行 | 候选的约束结果 |
|---|---|
| 441 | 定位 4 个 PHASER_IN_PHY 的 DQSFOUND 输出，登记原有 false-path 经过点 |
| 443、444 | 2 周期 setup 和 1 周期 hold 各匹配 8 个 PHASER_OUT_PHY 的 OSERDESRST 输出 |

网表对照中，218 条 CDC 路径的指纹、时钟对和判定一致，其中 12 条已同步。部分 CDC-010 说明现指向实际原语引脚。跳过连接清单也使用可定位的 PHASER 引脚作为来源。未命中约束诊断从 8 条降至 2 条，剩余两条均来自第 447 行的 `PHY_CONTROL` 查询。12 个 PHASER 实例由未知模块改为有方向和位宽的接口模型，对应的严格验收阻断保留在原语行为条目。24 个实际使用的 PHASER 时钟输出增加时序待核验诊断，分析警告从 145 条增至 164 条。两版均以退出码 5 阻断。建议 SDC 将 24 条针对这些输出的占位周期改为核验提示。

## 回归

专项项目同时使用 PHASER 输入、输出接口和独立的未知跨域。验证了引脚方向筛选、经过点解析、向量连接、旧时钟名称与实际引脚的对应、缺少周期和主时钟时的验收阻断，以及待核验时钟的建议 SDC 输出。基线没有具体的原语行为阻断项，候选可从原语网表位置审查诊断。

173 项专项 CTest 和 992 项完整 CTest 全部通过。 对照了 109 个固定的 SystemVerilog 和 VHDL 标准工程配置。除策略编号外，比较的报告字段、CDC 路径、验收判定、退出码和建议 SDC 一致，两版各报告 2,856 条 `CDC-UNDRIVEN`。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误。应用版本 0.96.1，Strict CDC 策略 165。

DMG 和 TGZ 分别通过镜像或压缩归档检查、签名、arm64 架构、系统 Tcl 链接、原生 Cocoa 报告和诊断导航，以及完整 CLI Strict CDC 验收。两个构建包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-phaser-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-phaser-packages"
```
