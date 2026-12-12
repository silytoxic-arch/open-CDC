# 将锁存器输入纳入 Strict CDC 覆盖

本阶段以本地提交 `74f9607` 为基线，构建版本为 OpenCDC 0.96.1。一个由两个独立时钟域分别提供数据和使能的 `always_latch` 用例在旧版返回 0，报告没有跳过项。新版遍历锁存器的数据与保持表达式，将不同源节点到锁存器的连接写入跳过项，并忽略锁存器自身的保持反馈。

Strict CDC 策略更新为 **5**。已知源时钟的连接增加 `excluded-destinations`。同时缺少两侧时钟的连接增加 `excluded-sources`，并标记 `missingClock` 为 `both`。该阶段记录连接和缺少的证据，锁存器的透明窗口及其时钟域仍待建模。

JSON 锁存器条目使用 `destinationLatch`、`destinationKind` 和 `destinationPin`，输入类型为 `value`，包含数据及使能依赖。已有寄存器条目继续使用 `destinationRegister`。HTML 和 Qt 的跳过连接明细显示目的类型及源位置。原生 VHDL 的 `guarded` 定向用例同时验证进入锁存器的连接和从锁存器到接收寄存器的连接。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **835/835** 通过。新增 Qt 测试验证两个跳过连接入口、目的类型和源代码跳转。
- 512 位定向用例按源节点聚合，数据总线与使能各记录一条跳过连接。
- lowRISC Ibex Demo System 固定提交 `d37beb753e19482eb054aefac73a27289bf72e47`，Apache-2.0。使用未修改的 `prim_generic_clock_gating`，顶层 `fixture` 提供两个独立的受约束时钟及来自另一时钟域的使能寄存器。试验 SDC 对门控输出指定目的时钟。基线通过验收，新版返回 5 并定位 `fixture.gate_src` 和 `fixture.b` 到 `fixture.u.en_latch` 的两个跳过连接。时钟分析、RTL、层级和 CDC 路径结果与基线一致。[上游门控单元](https://github.com/lowRISC/ibex-demo-system/blob/d37beb753e19482eb054aefac73a27289bf72e47/vendor/lowrisc_ip/ip/prim_generic/rtl/prim_generic_clock_gating.sv)
- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**。策略版本字段从 4 更新到 5。各配置的时钟分析、CDC 路径、阻断项和验收结论一致。`CDC-UNDRIVEN` 均为 2,860 条，4 个配置的诊断仅有排序差异。
- 挂载 arm64 DMG，用原生 Qt 和 CLI 验证 5 个定向用例，复核 Ibex 门控单元、Cam2DVI 和 Template_MiSTer。DMG 和归档包中的 CLI 报告在去除运行时间字段后逐项一致。应用通过本地 ad hoc 签名检查，DMG 和归档包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/latch-input-coverage-packages"
```
