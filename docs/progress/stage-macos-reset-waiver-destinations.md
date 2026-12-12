# 按接收寄存器匹配异步复位组豁免

基线为本地提交 `2f33c75`，OpenCDC 0.96.1、Strict CDC 策略 67。九个接收寄存器共用一个异步复位时，第一条接收端 `top.q_0` 的精确选择器可错误地豁免整组。命中八个预览成员的 `top.q_*` 也可错误地豁免预览之外的第九个成员。

策略 68 将接收端选择器应用于组内每个接收寄存器，包括预览之外的成员。每个组仍对应一条规则命中，一条豁免中的接收端条件必须覆盖整组。覆盖不足的条目会报告 `WAIVER-UNUSED`，CDC-006 仍参加验收。组指纹仍可用于豁免完整复位组。报告保留原有的成员预览和完整组大小，分析结果复用节点索引记录预览之外的成员。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建完成，921 项 CTest 全部通过。
- CLI 定向用例覆盖外部与寄存器驱动的异步复位。精确选择一个成员、选择全部预览成员以及指纹加部分接收端这三种情况均继续阻断 Strict CDC。覆盖完整组的通配符、原有组指纹和单寄存器精确选择器均通过验收。
- 对照了 109 个 SystemVerilog 与 VHDL 工程配置。扣除策略版本后，比对的 CDC 路径、诊断、时钟分析、Strict CDC 判定和建议 SDC 一致。
- Cam2DVI 默认 60 Hz 整板配置报告 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径。在本地工程副本中给 42 成员复位组添加仅匹配 `top.cmos_reset_delay_cnt` 的测试豁免。基线将该组标为已豁免，策略 68 报告该豁免匹配零次并保留该组的 CDC-006 风险。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。打包后的 CLI 通过七个定向用例，DMG 内采用 ad hoc 签名的 Cocoa 应用验证了部分覆盖被阻断和整组覆盖通过。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/reset-member-packages"
```
