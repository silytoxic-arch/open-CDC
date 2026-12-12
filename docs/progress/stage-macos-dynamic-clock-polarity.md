# 异或时钟的运行时极性

基线为本地提交 `8c49496`，OpenCDC 0.96.1、Strict CDC 策略 42。在两个寄存器分别使用 XOR 输出上升沿和 XNOR 输出下降沿的最小工程中，基线只记录主时钟 `A` 的上升沿，Strict CDC 通过。Icarus Verilog 13.0 仿真复现了主时钟上升沿、下降沿以及主时钟保持低电平时控制翻转触发的捕获。

策略 43 对有时钟证据的 XOR、XNOR 和归约 XOR 输入保留上升沿与下降沿。其他操作数继续参与门控控制的无驱动和环路检查。已证明的二值常量仍确定唯一边沿。含 X/Z 或重复动态操作数的歧义时钟继续报未解析。时钟根的寄存器总数按寄存器去重，边沿计数分别覆盖对应的捕获沿。

最小工程保留两个可能捕获沿，并以 `CLK-DYNAMIC-POLARITY` 阻断严格验收。Quartus 的延时参考引脚报告时钟沿歧义，依赖该引脚边沿的生成时钟保留未知波形。跨域回归的可见路径从两条增至三条。仅匹配上升沿的时序例外覆盖不了完整的跨域依赖。仅将下降沿关系标为异步时，三条路径均显示 `A (negedge)`。报告仍按寄存器端点汇总路径，寄存器域列出所有相关边沿。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，904/904 项 CTest 通过。
- 对比 109 个固定版本的真实工程配置。Strict CDC 判定、时钟域和跨域路径一致，无驱动诊断均为 2,857 条。五个 MiSTer 配置仅更新了 `CLK-MUX` 提示的文字。运行时极性的行为由专门回归和 RTL 仿真验证。
- arm64 DMG 和 tar.gz 均通过 SHA-256 校验。验证了 DMG 的临时签名和原生 Cocoa GUI。两种包内 CLI 对五个回归配置给出相同的报告和退出码。Cam2DVI 默认 60 Hz 整板保留 20 个时钟、7,006 个已解析寄存器和四组外部接收选通，分析结果与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/dynamic-polarity-packages"
```
