# 显式时钟声明中的非二值目标

基线为本地提交 `9d7327f`，OpenCDC 0.96.1、Strict CDC 策略 59。旧版能识别固定为 0 或 1 的声明目标。固定为 Z 的输出和可选择 X 数据端的多路选择器仍可被生成时钟声明当作具有已知时序的捕获域。最小工程的寄存器因而显示已解析并通过严格验收。

策略 60 检查显式主时钟和生成时钟的物理目标。直接的 X/Z、简单标量门上的非二值操作数，以及复用器的非二值选择或可选数据端都保留为未解析时钟。判断可经过已识别的固定转发或反相。RTL 能证明固定 0/1 时，仍按停止时钟处理。混合声明中的可用活动目标保留原有时序。没有可用目标的声明保留名称和诊断位置，周期、波形及 I/O 参考边沿不可用，Tcl 条件也无法从它取得已验证周期。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，921 项 CTest 全部通过。八个最小案例覆盖固定 X/Z、复用器数据端与选择端、标量门操作数、混合目标、被恒零屏蔽的 X，以及选中活动时钟的定值选择。其中五个原先通过的案例现因未解析寄存器被拦截。固定 X 的主时钟案例原先因未知跨域被拦截，现报告真实的时钟覆盖缺口。
- 对比 SystemVerilog 与 VHDL 语料的 109 个固定配置，分析诊断、时钟模型、跨域报告、严格验收判定和建议 SDC 均一致。报告中的严格验收策略编号更新为 60。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验，两种包内的 CLI 为八个案例生成相同报告。DMG 的 ad hoc 签名和 Cocoa 应用通过验证。Gowin Cam2DVI 默认 60 Hz 整板保留 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/declared-nonbinary-packages"
```
