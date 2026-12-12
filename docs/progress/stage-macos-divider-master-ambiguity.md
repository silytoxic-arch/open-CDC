# 分频主时钟歧义

基线为本地提交 `6c1524e`，OpenCDC 0.96.1、Strict CDC 策略 32。缩减工程的分频触发器可切换到周期分别为 10 ns 和 14 ns 的两个异步输入。基线选取第一个时钟 `A`，为分频结果推导了 20 ns 周期，并认定 `top.launch` 到 `top.sampled` 的数据依赖为同步。报告没有 CDC 路径，严格验收退出码为 0。

策略 33 要求隐式分频有唯一的已解析源沿。多个候选沿触发 `CLK-DIVIDE-AMBIGUOUS`，诊断列出候选时钟和极性。分频域保留，关系未知时继续检查跨域路径。已知分支不完整或源沿歧义时，配置的标称输入周期不参与分频周期推导。显式生成时钟指定可达主时钟时，周期校验使用该时钟。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**890/890 项 CTest** 通过，覆盖两个极性、部分未知输入、显式主时钟及打包前的 Qt 严格验收。
- 缩减用例保留 `top.div` 域，主时钟和周期字段为空，`top.launch` 到 `top.sampled` 的未知关系跨域路径重新出现。严格验收退出码改为 5。显式指定 `B` 时，二分频得到 28 ns。三分频约束与模型的二分频设置不符时，告警按 `B` 的 14 ns 核对。
- 固定选择 `A` 时，分频域继承 `A` 的关系和 20 ns 周期，严格验收退出码为 0。
- 重新交换两个候选分支的顺序，仍得到同一未知关系跨域路径，报告列出两个候选沿。
- 对比 109 个 SystemVerilog 和 VHDL 工程配置。除策略版本号外，时钟分析、CDC 路径、诊断和严格验收结果均与基线一致，`CDC-UNDRIVEN` 诊断总数均为 2,858。
- arm64 DMG 和 tar.gz 已生成。DMG 完整性、Cocoa 应用的本地临时签名和两个归档的 SHA-256 均通过验证。打包 CLI 和原生 GUI 对固定及歧义用例给出一致的验收结果。Cam2DVI 默认 60 Hz 整板分析与基线一致，包含 20 个时钟及 7,006 个已归域寄存器。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/divider-master-packages"
```
