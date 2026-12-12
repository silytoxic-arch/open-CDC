# 单比特逻辑时钟门控

基线为本地提交 `98d8c36`，版本为 OpenCDC 0.96.1。缩减工程使用单比特 `clk && en` 和嵌套的 `combined || hold_high`。基线在逻辑门处停止追踪，两个寄存器均缺少时钟域，严格验收退出码为 5。

Strict CDC 策略 29 对两个输入均为单比特的逻辑与门和逻辑或门复用位运算时钟门的规则。源时钟判断使用同样的规则，支持嵌套组合门。常量仍能封锁或直通，动态控制继续用于依赖覆盖检查。缩减工程正确保留上升及下降沿，并通过严格验收。多比特逻辑归约继续报告为未解析。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**880/880 项 CTest** 通过。回归覆盖嵌套逻辑门、相反捕获沿、常量封锁和直通、无驱动控制、多比特归约和 Qt 严格验收。
- 完整 MiSTVGA 与基线逐项一致，仍有 841 个寄存器归域、316 条 CDC 路径，严格验收退出码为 3。
- 比较了 109 个 SystemVerilog 和 VHDL 工程配置。除策略版本号外，时钟、CDC、诊断和严格验收结果均与基线一致，`CDC-UNDRIVEN` 诊断总数为 2,858。
- 本地生成了 arm64 DMG 和 tar.gz。验证通过的内容包括 DMG 完整性、原生 Cocoa 应用的本地临时签名、四个回归用例的 CLI 和 GUI 报告，以及两个归档的 SHA-256 校验。Cam2DVI 默认 60 Hz 配置的报告与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/logical-clock-packages"
```
