# 固定操作数的时钟门

基线为本地提交 `6a2d3d7`，版本 OpenCDC 0.96.1。缩减用例中，常量经网络别名进入时钟门。基线将六个寄存器都归入活动的门控时钟，两个实际封锁的时钟通过验收，异或常量 1 的捕获沿也被错误报告为上升沿。

Strict CDC 策略 27 将连线和端口绑定上的常量送入时钟门计算。AND 的 0 或 OR 的 1 使时钟固定，时钟源集合为空。直通门保留源边沿，XOR/XNOR 根据常量决定是否反相。X/Z 与动态时钟混合且无封锁规则时，或 X/Z 用作时钟复用器的选择值时，时钟按未解析处理。追踪沿用现有的显式时钟源边界。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**877/877 项 CTest** 通过。新增回归经子模块端口传入常量，验证两个封锁状态、两个直通沿和两个反相沿，并覆盖非二值的门控和时钟复用器选择信号。
- 比较了 **109 个固定工程配置**。诊断、时钟模型、RTL 数据、CDC 路径和严格验收结论均与基线一致，两版均报告 2,860 条 `CDC-UNDRIVEN`。
- 完整 MiSTVGA 仍有 841 个寄存器归域、316 条 CDC 路径，严格验收退出码为 3。Cam2DVI 默认 60 Hz 配置的建域、CDC 和验收数据与基线一致。
- DMG 和 tar.gz 通过 SHA-256 校验，包内 CLI 与本机构建逐字节一致。DMG 应用通过本地临时签名校验，原生 Cocoa 应用与包内 CLI 对四个正反用例给出一致的验收结论。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/clock-fixed-gates-packages"
```
