# 固定选择的数据复用器

基线为本地提交 `77403e4`，OpenCDC 0.96.1、Strict CDC 策略 37。策略 38 只沿已证明固定选择的输入追踪数据，保留有效的无驱动诊断、直接连接属性及极性。证明沿连线和支持的逻辑门求值，遇到显式时钟或内置原语模型输出时停止。动态选择及 X/Z 选择维持保守分析，宽总线仍按整段处理。

真实工程验证发现 `xpm_fifo_async` 内置模型的 `data_valid` 是占位常量。SURF 将该端口接入 FIFO 输出流水级，再反馈读使能。读使能仍保留依赖，因此四个 SURF UltraScale+ Ethernet 配置原有的 FIFO 跨域路径均保留。

ao486 的 UART 在 `gh_baud_rate_gen.vhd` 中通过 `ieee.std_logic_unsigned` 用 16 位计数器比较 8 位字面量。旧前端按预定义数组相等处理，将 `rCE` 错误折叠为零。VHDL 导入现在识别 Synopsys 有符号和无符号向量的 `=`、`/=` 重载，并按包的符号规则扩展操作数。普通数组相等仍按长度与元素值比较。 [GHDL 运算符解析说明](https://ghdl.github.io/ghdl/using/InvokingGHDL.html#ieee-library-pitfalls)

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**899/899 项 CTest** 通过，含 CLI 和 Cocoa GUI 验收。
- 固定选择缩减用例中，跨域路径由 4 条降为 2 条，无驱动诊断由 3 条降为 1 条。保留 `src_left → q_low`、`src_right → q_high` 和有效输入 `absent_live`。动态用例仍保留 4 条路径和 3 条无驱动诊断。8,192 位用例保留完整的有效跨域总线。VHDL 回归覆盖有符号、无符号和预定义数组比较。
- 使用 `tools/ci/sv-corpus.sh` 和 `tools/ci/vhdl-corpus.sh` 的固定上游版本，在本地对比 109 个真实工程配置。全部严格验收结论保持一致，`CDC-UNDRIVEN` 诊断总数均为 2,858。忽略策略版本和运行时间后，21 个配置的报告字段发生变化，其中 7 个配置的跨域路径计数变化。
- Template、NES、SNES、C64 和 Atari800 的 `HDMI_BLACKOUT` 均接零，各移除 7 条通往 `ascal.o_newres` 的不可达路径。MiSTVGA 的 `swblack` 使用默认零值，移除 6 条同类路径，向有时钟域的寄存器提供数据但自身时钟域无法解析的寄存器由 312 个降为 300 个。七条更新后的 SystemVerilog 语料断言均与实际 CLI 输出匹配。
- ao486 的 `HDMI_BLACKOUT` 同样接零，`VGA_SCALER=1` 固定 HDMI 视频选择。修复 UART 比较后，两路 UART 的字长计数和奇偶检查原有的 4 条跨域路径均保留。报告总路径数从 1,521 增至 1,530，其中 22 条新增路径进入接收和超时检测逻辑。旧报告中 3 条 UART 接收就绪边沿检测的复位同步器识别结果随真实数据依赖恢复而消失，每个 UART 时钟域仍报告异步复位违规。
- f32c 与 usb2device 的路径计数保持一致，分别更新了路径中的逻辑描述及汇聚信息。其余变化涉及 RTL 单元、连线和使能表达式，或 Taxi 跳过连接的顺序。固定语料版本及目标在两份语料脚本中记录。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。已验证 DMG 完整性及本地临时签名，包内 CLI 与原生 GUI 给出一致的验收结果。Cam2DVI 默认 60 Hz 的 20 个时钟、7,006 个已解析寄存器及整板报告与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/fixed-mux-packages"
```
