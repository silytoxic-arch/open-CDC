# 验证混合语言输出连接的可写目标

基线为本地提交 `b06bf8f`，OpenCDC 0.96.1。旧版通过读取表达式的方式处理来自 SystemVerilog 的显式实参。在两个最小用例中，VHDL 输出分别绑定到 `4'b0000` 和为 XOR 运算生成的临时网，Strict CDC 均返回 `0`。新版按 VHDL 端口方向校验目标，报告 `FE-MIXED-PORT`，指出具体端口和表达式位置，两例均返回 `1`。

命名和位置式连接都使用此检查。可写信号、静态切片和这些目标的拼接保留原来的位顺序。双向端口使用网作为目标。输入常量与显式留空的输出仍可使用。无法静态表示的目标保留端口诊断。Strict CDC 沿用策略版本 4。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **827/827**。覆盖命名常量、位置式计算表达式、大小写不同的显式端口名、静态拼接、开放输出、双向端口的网和变量对照，以及原生 Qt 验收。
- ao486 MiSTer 固定提交 `628ddbcb101f836812981b06367b5080161fad4f`，使用 BSD 许可的 VGA RTL。器件 Cyclone V `5CSEBA6U23I7`，顶层 `sys_top`，保留 `sys/sys_top.sdc` 与 `ao486.sdc`。工作副本把 `plane_ram_0.q_b` 改接到同一网的两个静态切片，时钟归域、RTL、1,523 条 CDC 路径及验收逐项一致。把同一输出改接 XOR 后，旧版保留 1,523 条路径和零分析错误，新版在该端口报告错误。
- 对照 **109 个固定 SV/VHDL 工程配置**。时钟归域、CDC 路径、诊断内容及验收结论保持一致。5 个配置的既有诊断顺序有差异。
- 只读 DMG 的原生 Qt 和 CLI 验证五个定向用例和 Template MiSTer。包内 CLI 复验 ao486 的静态拼接与 XOR 两例，以及 Cam2DVI 的原有报告。DMG 和压缩包的定向 JSON 一致，镜像完整性、应用本地临时签名及 SHA-256 均通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "$PWD/mixed-output-targets-packages"
```
