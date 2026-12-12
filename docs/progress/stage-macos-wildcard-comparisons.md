# 按有效位追踪 SystemVerilog 通配比较

基线为本地提交 `2c9867c`，OpenCDC 0.96.1、Strict CDC 策略 79。右操作数的通配位置仍把左侧信号引入分析，可能掩盖决定比较的固定不匹配，也会妨碍识别真正参与比较的同步位。

策略 80 对 SystemVerilog 的 `==?`、`!=?` 和整型 `inside` 条目，在运算宽度对齐后排除右侧在生成中间表示时已知为 X/Z 的位置。余下位保留原顺序。只剩二进制模式时，共享等于或不等于逻辑分析实际比较。模式全为通配时，匹配恒真。右侧仍含动态位时，保留这些位置的通配比较及相关依赖。

## macOS 验证

- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，CTest 921 项全通过。
- 九个定向用例覆盖恒真和恒假、单比特正反匹配、`inside`、静态和混合模式、被遮掉或实际参与比较的未驱动位。旧版在固定不匹配时报告的失活跨域已排除。被忽略的位也不再产生未驱动诊断。
- 中间表示测试验证 `inside` 表达式和 `case inside` 条目确实移除了相应位，并保留其余比较与完整覆盖判断。
- 对比策略 79 和 80，109 个固定语料配置的 CDC 判定一致，`CDC-UNDRIVEN` 合计均为 2,856 条。另以三级同步深度对比 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3，路径数分别为 243、138、7 和 209，路径结论一致。
- `qualifier-wild-packages` 中的 DMG 和 tar.gz 均通过 SHA-256 校验。验证了 DMG 的只读挂载和应用的临时签名，包内 CLI 与原生构建及 tar.gz 中的 CLI 字节一致。DMG 内的 CLI 和 GUI 通过九个定向用例。额外的时钟用例区分了固定停钟与转发原时钟。用 tar.gz 内的 CLI 验证 Cam2DVI 60 Hz 板卡示例，得到 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径，路径描述与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/qualifier-wild-packages"
```
