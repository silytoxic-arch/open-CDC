# 分析 Verilog 的 casez 和 casex 分支

基线为本地提交 `23bf7d9`，OpenCDC 0.96.1、Strict CDC 策略 81。用带未驱动位和固定不匹配的选择器复现，旧版仍追踪本应忽略的信号，也会保留恒不匹配的跨域路径。

策略 82 为两种匹配建立独立的中间表示。`casez` 将两侧的 Z 视为通配，X 保留为具体值。`casex` 将两侧的 X 和 Z 视为通配。常量分析在生成中间表示和解析实例连线后应用同一套规则。任何确定的不匹配位置都可以排除分支，固定匹配时保留源代码中的优先顺序。计算分支覆盖时，选择器中直接可见的 X 继续按 `casez` 的具体值检查，避免把只覆盖二进制值的条目当作默认分支。

动态对称匹配可能通过另一侧的通配值成立，因此该条件本身不提供指定二进制电平的同步限定证据。尚无法解析的有效位保留其依赖。未在中间表示中确定取值的选择位仍沿用现有的二进制硬件覆盖推断。

## macOS 验证

- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，CTest 921 项全通过。
- 11 个定向数据用例覆盖两侧通配、跨实例通配、`casez` 对 X 的精确比较、应保留的未驱动诊断、不匹配分支、源序优先和不完整覆盖时的寄存器使能。时钟用例确认一个停钟和三个转发主时钟 `P` 的分支。
- 对比 109 个固定语料配置，Strict CDC 判定、诊断、时钟和建议 SDC 一致，`CDC-UNDRIVEN` 均为 2,856 条。10 个配置因通配比较与普通等值比较使用独立的运算类型，分别增加 1 至 86 个中间表示单元和相应临时信号。ao486 的两条路径中的临时复用器编号变化，路径指纹、分类和规则结果一致。受影响的 10 项 CLI 检查全部通过。soc_axi_func 和 ULX3S ZX Spectrum 的总告警断言补计了基线已有的 8 条和 4 条未驱动诊断。
- 以三级同步深度对比 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3，路径数分别为 243、138、7 和 209，路径指纹、同步器分类及验收结论均一致。
- `case-matching-packages` 下的 DMG 和 tar.gz 均通过 SHA-256 校验。验证了 DMG 内应用的临时签名，使用包内 CLI 和 Cocoa GUI 通过 11 个定向数据用例，并使用 CLI 复核四个时钟结果。两个安装包内的 CLI 均与原生构建字节一致。用 tar.gz 内的 CLI 验证 Cam2DVI 60 Hz 板卡示例，得到 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/case-matching-packages"
```
