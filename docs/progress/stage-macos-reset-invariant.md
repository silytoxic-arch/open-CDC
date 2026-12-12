# 从上电值和异步复位证明固定输出

基线为本地提交 `f8253d3`，OpenCDC 0.96.1、Strict CDC 策略 86。基线已排除被持续激活复位覆盖的时钟写入。对于上电值与复位值一致的输出，基线仍可能报告跨域或使用未验证门控时钟。用三位寄存器复现时，只有中间位的复位值与上电值不同，三位却共同进入组合依赖。

策略 87 按位检查二进制上电值。当已知激活的异步复位封住时钟写入，且所有可能更早生效的复位以及该复位只保持原位或加载相同常量时，该位保持上电值。时钟分析可采用这个固定电平。CDC 图在合并信号范围前排除固定位，保留范围中间真正可能变化的位。缺少二进制上电值、可达复位值不同、依赖未验证厂商模型的情况仍保留原分析边界。

## macOS 验证

- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，924 项 CTest 全部通过。
- 定向用例的跨域路径从 8 条降为 4 条。三位寄存器的归约路径从 3 位收窄到实际可能变化的 1 位。门控表达式还原到主时钟 B，消除 `CLK-GATE-EDGE`。缺少上电值或较高优先级复位能加载不同值时，仍报告相关路径。用作时钟源的停钟寄存器只有在上电值与复位一致时才解析为固定电平。
- 对比 109 个固定工程配置，严格验收、时钟、跨域路径、诊断和建议 SDC 均一致，`CDC-UNDRIVEN` 共 2,856 条。
- 以三级同步深度对比 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3，路径数分别为 243、138、7 和 209。路径指纹、同步器分类和验收结论均一致。
- `reset-invariant-packages` 下的 DMG 和 tar.gz 均通过 SHA-256 校验。只读挂载后核验应用的临时签名，包内 CLI 和 Cocoa GUI 通过定向用例，两个包内的 CLI 与原生构建字节一致。包内 CLI 分析 Cam2DVI 60 Hz 板卡示例，得到 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径，路径描述一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/reset-invariant-packages"
```
