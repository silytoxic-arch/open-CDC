# 时钟复用器的常量数据端

基线为 OpenCDC 0.96.1，本地提交 `05644c0`，Strict CDC 策略 29。缩减工程从顶层向子模块传递二值常量。基线无法解析选择端直通和反相形成的时钟，将一个下游使能当作时钟，并把另一个固定选择后的使能当成第二个时钟。有效工程的严格验收退出码为 5。另一个工程的两个动态时钟复用器分别可选择直接连接的 X 和通过子模块端口连接的 Z，但基线错误地通过了严格验收。

策略 30 在追踪时钟和判断上游信号是否为时钟时使用同一组已解析的复用器输入。固定选择只处理选中的数据端。两个相同的二值数据端产生固定时钟，互补的二值数据端保留选择信号的时钟及对应极性。动态选择可接通 X 或 Z 常量时，该复用器的输出时钟按未解析报告。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**882/882 项 CTest** 通过，含两个新增 Qt 严格验收用例。
- 有效工程的五个寄存器均追踪到 `P` 的正确捕获沿，严格验收退出码由 5 改为 0。X 和 Z 反例均报告未解析，严格验收退出码由 0 改为 5。回归覆盖固定选择跳过无效数据端和门控判断忽略未选中的时钟数据端。
- 对本地基线和候选运行了 109 个 SystemVerilog 与 VHDL 工程配置。除策略版本号外，时钟分析、CDC 路径、诊断及严格验收等比较字段均一致，`CDC-UNDRIVEN` 诊断总数为 2,858。
- arm64 DMG 和 tar.gz 已生成。验证通过的内容包括 DMG 完整性、Cocoa 应用的本地临时签名、打包版 CLI 和 GUI 的两个用例结果及两个归档的 SHA-256 校验。Cam2DVI 默认 60 Hz 的整板结果与前一版一致，包含 20 个时钟及 7,006 个已归域寄存器。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/mux-arms-packages"
```
