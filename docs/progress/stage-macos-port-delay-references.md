# 检查缺少时钟参考的 I/O 延迟

本阶段以本地提交 `7c1273a` 为基线，构建版本为 OpenCDC 0.96.1。旧版仅在汇总中记录省略时钟参考的 `set_input_delay` 和 `set_output_delay`，两类最小用例均通过 Strict CDC。策略 **8** 在读完全部约束文件后，逐位核对这些声明。缺少 `-clock` 和 `-reference_pin` 且缺少完整端口例外的声明会产生 `CON-PORT-DELAY-NO-REFERENCE`，并触发 `unreferenced-port-delays`。使用 `-quiet` 时诊断为信息，验收仍能定位声明行并阻断。

完整例外覆盖同一输入端口作为起点，或同一输出端口作为终点，并涵盖 setup 和 hold。另一端保持开放。两个独立例外可跨文件合并。仅覆盖部分位、有边沿限制或只涵盖一种检查的例外保留未覆盖项。省略参考的声明不进入有效延迟列表，已有的有效时钟和延迟继续生效。Vivado 的输出延迟需要参考时钟。[AMD 约束指南](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Using-Output-Delay-Options)

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **838/838** 通过。新 Qt 用例验证 `-quiet` 声明可从 Strict CDC 进入诊断和原始约束位置。
- Corundum 固定提交 `1ca0151b97af85aa5dd306d74b6bcec65904d2ce`，BSD-2-Clause-Views。ZCU106 网卡的原始 `fpga.xdc` 对 `led[*]` 使用完整输出例外，随后声明省略时钟的输出延迟。定向用例保留原始第 28 至 29 行，并用小型顶层驱动相同的八位端口。完整例外通过。缩小例外后，旧版仍通过，新版只报告 `fpga.led[0]` 并定位第 29 行。时钟分析和 CDC 结果与缩小例外的基线一致。[Corundum ZCU106 XDC](https://github.com/corundum/corundum/blob/1ca0151b97af85aa5dd306d74b6bcec65904d2ce/fpga/mqnic/ZCU106/fpga_pcie/fpga.xdc)
- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**，包括原始 Corundum ZCU106。时钟分析、CDC 路径和验收通过状态一致，`CDC-UNDRIVEN` 均为 2,860 条。ArtyS7-RPU-SoC 固定提交 `a2826f5ea72b12eac3c32a40d2ba641ca9e0e32b`，Apache-2.0。新版将其第 214 行的 LED 输出延迟报告为 4 个未覆盖位，保留原有 10 条跨域路径。更新后的语料断言已通过该工程的实际 CLI 输出验证。其他 4 个有差异的工程仅改变诊断排序。[ArtyS7 原始 XDC](https://github.com/Domipheus/ArtyS7-RPU-SoC/blob/a2826f5ea72b12eac3c32a40d2ba641ca9e0e32b/ArtyS7_RPU_SoC.srcs/constrs_1/imports/Arty-S7-50-Rev-B-Master.xdc)
- 方向错误和空端口查询继续给出目标问题的诊断。挂载 arm64 DMG 用原生 Qt 和 CLI 验证 8 个定向用例，并复核 Corundum LED 约束、Cam2DVI 和 Template_MiSTer。DMG 和归档包中的定向报告在去除运行时间字段后逐项一致。应用通过本地 ad hoc 签名检查，DMG 和归档包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/port-delay-reference-packages"
```
