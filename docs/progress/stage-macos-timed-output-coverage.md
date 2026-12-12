# 检查带时序约束的输出驱动源

本阶段以本地提交 `2e70ca7` 为基线，构建版本为 OpenCDC 0.96.1。最小用例把无输入时钟域的 `top.raw` 直通至有输出延迟的 `top.y`。旧版通过 Strict CDC。策略 **6** 返回 5 和 `unverified-output-connections`，并给出输出位、参考时钟、采样边沿和约束行。

检查沿用已有 `set_output_delay` 生效规则。替换掉的约束不会生成条目。覆盖 setup 和 hold 的端点例外可排除该连接。只覆盖 setup 的例外以及需要未知源时钟边沿的例外仍保留未验证连接。具有可用源时钟的异步驱动继续按已有规则报告，混合驱动用例同时包含已识别跨域和未验证连接。

JSON 的 `cdc.skippedConnections.toTimedOutputs` 按源节点、输出位和生效约束记录连接。HTML 提供明细入口。Qt 可从明细打开源、输出端口，或跳到 SDC/XDC 的约束行。513 位用例在 JSON 保留全部 513 条连接，HTML 预览显示 500 条。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **836/836** 通过。新增 Qt 用例核对报告链接、参考时钟以及三个源码位置的跳转。
- MiSTVGA 固定提交 `6de2899da398524183b22484d996498793a50589`，使用 Arria V GX 的原始 Quartus 工程，顶层为 `a5gx_mistvga_top`。原始 `a5gx_mistvga.sdc` 的第 37 和 38 行各有 130 条未验证连接，参考时钟为 `ssram_clk_out`。原有 316 条 CDC 路径保留。新增条目均来自时钟域未解析的寄存器。[上游 SDC](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/a5gx_mistvga.sdc)
- lowRISC Ibex Demo System 固定提交 `d37beb753e19482eb054aefac73a27289bf72e47`，Apache-2.0。未改动的 `prim_generic_clock_gating` 试验增加两条未验证输出连接，分别来自 `fixture.b` 和 `fixture.u.en_latch`，均通往 `fixture.gated`。与基线相比，RTL、层级、时钟分析和跨域结果一致。
- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**，时钟分析、已识别 CDC 路径、输出跨域和通过状态一致。`CDC-UNDRIVEN` 均为 2,860 条。MiSTVGA 增加 260 条覆盖明细和对应阻断项，其他 5 个有差异的配置仅改变诊断顺序。
- 挂载 arm64 DMG 后，用原生 Qt 和 CLI 验证 7 个定向用例，复核 Ibex 门控单元、Cam2DVI 和 Template_MiSTer。DMG 和归档包中的定向 CLI 报告在去除运行时间字段后逐项一致。应用通过本地 ad hoc 签名检查，DMG 和归档包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/timed-output-coverage-packages"
```
