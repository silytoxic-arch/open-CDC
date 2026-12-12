# 门控时钟引入的捕获边沿

基线为本地提交 `eab069d`，OpenCDC 0.96.1、Strict CDC 策略 56。在最小工程中，`clk & en` 的输出捕获由 `clk` 发射的数据。外部使能和同沿更新的使能都会让旧版把捕获寄存器并入主时钟域，报告零条跨域路径并通过严格验收。Icarus Verilog 13.0 确认外部使能在 8 ns 触发了寄存器捕获，主时钟的相邻边沿发生在 5 ns 和 10 ns。

策略 57 适用于自动追踪的单源与门、或门、可识别的归约门和带二值常量支路的多路选择器。使能可能在主时钟的非屏蔽电平变化时，分析保留一个独立的门控捕获域、主时钟标识和 `CLK-GATE-EDGE` 诊断。物理别名共享同一个域。反沿触发器或仅在屏蔽电平透明的锁存器能证明相应使能在其余时间保持。组合与门和或门传递同一主时钟的两种极性时，仍报告运行时极性变化。建议 SDC 将时序未经验证的门控时钟列为待复核项。此阶段的推断范围是隐式单源门控。锁存器自身的输入覆盖继续使用现有严格验收规则。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，921 项 CTest 全部通过。外部使能、同沿使能和零值支路选择器各报告一条未知跨域路径。下降沿更新的与门使能和上升沿更新的或门使能通过严格验收。低电平透明的锁存器保持主时钟关系，仍有独立的锁存器输入覆盖阻断。
- 对比 SystemVerilog 与 VHDL 语料的 109 个固定配置，8 个报告的跨域路径变化，路径总数净增 185 条，未知关系路径净增 204 条。所有配置的严格验收通过或阻断判定一致。七个 MiSTer 工程经 `lltune[6]` 将由 `cfg_done` 门控的输入时钟送到 `pll_hdmi_adj`。例如 `i_vss_delay` 到 `ivss` 的原有路径保留端点和指纹，发射域改为门控域，关系改为未知。ao486 的部分路径此前依赖原捕获域内的资格信号，重新建域后归入未知关系。Nestang 的两个 DualShock 接收器用 `~psSEL & RXWT` 捕获数据，保留 638 个寄存器的时钟归属，路径从 27 条增至 49 条。八个配置均通过更新后的语料断言。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验，DMG 的 ad hoc 签名和 Cocoa 应用通过验证。两种包内的 CLI 对六个门控案例生成相同的报告。Gowin Cam2DVI 默认 60 Hz 整板报告保留 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径，其中 236 条关系未知。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/clock-gate-edges-final-packages"
```
