# 保留 casez 的原始覆盖条件

基线为本地提交 `44df5e2`，OpenCDC 0.96.1、Strict CDC 策略 82。用子模块输出 X 驱动 `casez` 选择器的高位。二进制标签覆盖 0 和 1 时，旧版仍把最后一个标签当作默认项，低位不满足匹配条件也会报告数据进入目标寄存器。相同问题可使由 `casez` 控制的时钟错误转发。

策略 83 分别证明四态覆盖和二进制覆盖。对常量条目验证 0、1 和 X 即可证明四态覆盖，因为选择器上的 Z 匹配该位置的任意值。重复引用的同一位只分配一个取值。四态覆盖检查的变量和运算量有上限，超出时保留原始条件。

只有二进制覆盖成立时，保留综合覆盖所需的赋值信息和原始末项条件。实例连线解析到原先未知的比较位为 X 时，使用实际的末项匹配。条件为假时，保留已声明的先前赋值或寄存器反馈。二进制或有通配意义的 Z 继续采用可验证的匹配，未证明为 X 的活动信号沿用硬件覆盖假设。显式 `default`、全覆盖属性和二态选择器沿用现有语义。

## macOS 验证

- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，完整 CTest 922 项全通过。
- 五个跨实例数据用例分别验证固定 X 的条件更新与保持、Z、二进制值和显式覆盖 X 的完整分支。基线将三个时钟均识别为主时钟转发。策略 83 将选择器或动态标签为 X 且条件不满足的两条路径识别为停钟，并确认另一条仍转发主时钟 `P`。
- 对比 109 个固定语料配置，严格验收、CDC 路径、诊断、时钟和建议 SDC 一致，`CDC-UNDRIVEN` 均为 2,856 条。7 个配置因保留末项条件和分支选择，分别多出 9 至 197 个中间表示单元，锁存器数量均为 0。受影响的 7 项 CLI 检查通过。Tang Nano 9K Picotiny 的总告警断言补计了基线已有的一条未驱动诊断。
- 以三级同步深度对比 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3，路径数分别为 243、138、7 和 209，路径指纹、同步器分类和验收结论均一致。
- `case-coverage-packages` 下的 DMG 与 tar.gz 均通过 SHA-256 校验。核验 DMG 内应用的临时签名、包内 CLI 和 Cocoa GUI 运行的五个数据用例，以及包内 CLI 的三个时钟结果。两个安装包内的 CLI 均与原生构建字节一致。tar.gz 内的 CLI 在 Cam2DVI 60 Hz 板卡示例上确认 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/case-coverage-packages"
```
