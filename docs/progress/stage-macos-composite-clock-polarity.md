# 条件选择和组合门的时钟极性

基线为本地提交 `da93b8e`，OpenCDC 0.96.1、Strict CDC 策略 43。条件表达式 `select ? clk : ~clk` 和等价的与或门都能传递主时钟的两个极性，基线记录了两个边沿并通过严格验收。另一个用例把有约束的 `clk` 接到选择端，表达式 `clk ? mode : ~mode` 的寄存器域在基线中只列出数据输入 `mode`，产生一条时钟关系未知的路径。

策略 44 在合并组合时钟来源时检测同一时钟的正反相，同时保留所有已识别的捕获沿。互补数据端可经连线、反相和单源归约识别。选择端有时钟证据时，其两个边沿参与建域，普通数据端继续作为门控控制进入依赖检查。前述用例的捕获域都包括 `A` 的上升沿和下降沿，并以 `CLK-DYNAMIC-POLARITY` 阻断严格验收。嵌套门控保留该结果。两个操作数都有时钟证据时，回归用例保留 `A` 和 `B` 的四个边沿。

选择端和互补数据端来自同一个动态信号时，寄存器时钟保留未解析状态。固定选择、同相数据端和各自以唯一极性到达的不同主时钟通过独立回归。无驱动的互补数据端继续报告 `CDC-UNDRIVEN`。Icarus Verilog 13.0 仿真验证了三种等价写法都可在主时钟上升沿、下降沿以及主时钟保持低电平时的控制翻转触发捕获。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，905/905 项 CTest 通过。
- 对比 109 个固定版本的工程配置。除策略版本字段外，分析结果和 Strict CDC 判定一致，`CDC-UNDRIVEN` 诊断均为 2,857 条。运行时极性的变化通过专门回归和 RTL 仿真验证。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验，DMG 的 ad hoc 签名和原生 Cocoa 应用通过验证。两种包内 CLI 对四个回归配置的报告和退出码一致。Cam2DVI 默认 60 Hz 整板继续解析 20 个时钟和 7,006 个寄存器，分析结果与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/composite-polarity-packages"
```
