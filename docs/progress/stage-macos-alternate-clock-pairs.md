# 多时钟连接中的待复核时钟对

基线为本地提交 `6f99c6a`，OpenCDC 0.96.1、Strict CDC 策略 63。最小工程以组合时钟驱动数据和异步复位寄存器。两条连接都存在已声明异步的输入时钟对，也有涉及未验证门控的候选时钟对。旧版只选异步对作为代表，两个待复核对均不出现在报告中。

策略 64 保留代表路径及其既有指纹，同时单列其他有已知时序不确定的时钟对。单独报告的路径有独立指纹，评估限定边沿的例外时使用该路径实际涉及的时钟对和边沿。一个上升沿被切除时，同一时钟对的未验证下降沿仍可报告。异步复位仍按源及捕获域分组，物理复位输入连接的统计每条连接计一次。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，921 项 CTest 全部通过。在默认策略和 `assume_sync` 下，组合时钟案例保留原有两条异步路径，并恢复两条门控域未知路径，覆盖数据和异步复位。互斥声明抑制明确排除的对。边沿限定的数据例外仅影响所选连接。另验证了同一时钟对的下降沿以及组合时钟位于发射侧时的待复核路径。
- 对比 SystemVerilog 与 VHDL 语料的 109 个固定配置，诊断、时钟模型、跨域报告、严格验收判定和建议 SDC 均一致。报告中的严格验收策略编号更新为 64。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。两种安装包内的 CLI 为五个案例生成相同报告，DMG 的 ad hoc 签名和 Cocoa 应用通过验证。Cam2DVI 整板保留 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/crossing-pairs-packages"
```
