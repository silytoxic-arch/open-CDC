# 严格验收报告未建模的时钟约束

基线为本地提交 `823f7b7`，OpenCDC 0.96.1、Strict CDC 策略 93。一个输入与寄存器归属同一时钟的最小工程执行了 `set_case_analysis`、`set_clock_sense -stop_propagation` 和 `set_disable_timing`。三条命令只出现在文件级忽略摘要里，严格检查返回 0。

这些约束可以固定模式、限定时钟的极性或传播范围，或停用时序弧。它们都可能影响时钟分析所采用的条件。见 [AMD 的模式约束](https://docs.amd.com/r/2026.1-English/ug835-vivado-tcl-commands/set_case_analysis)、[时钟传播约束](https://docs.amd.com/r/2022.1-English/ug835-vivado-tcl-commands/set_clock_sense)和[时序弧说明](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Disabling-Timing-Arcs)。

策略 94 将执行到的每条命令记录为 `CON-UNMODELED-CLOCK-CONSTRAINT`，附源文件、行号和实例范围。Strict CDC 将这些信息诊断计入 `unmodeled-clock-constraints`，`-quiet` 也需复核。分析仍从 RTL 和已应用的约束计算建域与 CDC。建议 SDC 保留基础时钟建议，将依赖传播关系的生成时钟与时钟组留待人工确认。

## 本地 macOS 验证

- 最小工程返回 5，记录三条信息诊断。CLI JSON 和 HTML 显示同一个阻断项，HTML 可联到源诊断，Cocoa GUI 状态显示对应计数。
- 定向回归覆盖 `-quiet`、按模块引用加载的 XDC、未执行的 Tcl 分支以及时钟不确定度设置。仅含后二者的对照工程通过严格验收，也保留正常的生成时钟和时钟组建议。两组报告的建域和 CDC 内容一致。
- 把 Analog Devices HDL 提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f` 的原始 AD9656-FMC ZCU102 `system_constr.xdc` 加载到带参考时钟的最小 RTL 测试壳。新诊断逐条指向第 70 至 74 行的 RX 选择约束，原有诊断、时钟模型和 CDC 一致。该测试覆盖原始约束文件的解释。
- 使用两版打包及构建的 CLI 对比固定 SystemVerilog 与 VHDL 语料的 109 个工程配置，每项执行 `analyze --quiet --require-clean --json ... --suggest-sdc ...`。两版的时钟模型、CDC、诊断、严格验收判定及建议 SDC 一致。
- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，925 项 CTest 全部通过。DMG 和 tar.gz 的 CLI 字节一致，应用使用本地 ad hoc 签名。只读挂载 DMG 后，CLI、HTML、建议 SDC 和 Cocoa GUI 的通过及阻断烟测均通过，两个文件均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/clock-constraint-coverage-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/clock-constraint-coverage-packages"
```
