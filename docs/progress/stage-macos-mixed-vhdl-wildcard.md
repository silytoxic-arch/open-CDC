# SystemVerilog 通配连接绑定 VHDL 端口

基线为本地提交 `dc82975`，OpenCDC 0.96.1。最小工程通过 `sampler u(.*)` 连接 VHDL 实体。旧版留下空的时钟、数据和输出，Strict CDC 返回 `5`。新版在实例所在的 SystemVerilog 作用域中按 VHDL 端口的声明拼写查找同名实参，恢复三个连接，验收返回 `0`。

显式命名连接优先，包括显式留空后使用已声明的输入默认值。通配查找区分大小写，缺少同名实参的输入可使用已声明默认值。宽度检查在泛型特化和记录字段展开后执行。必需实参缺失、位宽不符或输出目标不可写时报告 `FE-MIXED-PORT`。通配输出进入原有多驱动检查。Strict CDC 保持策略版本 4。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **822/822**。覆盖显式连接优先、显式留空、生成块同名信号、精确大小写、端口宽度、缺失实参、只读输出目标、多驱动和 Qt 验收。
- ao486 MiSTer 固定提交 `628ddbcb101f836812981b06367b5080161fad4f`，VGA 和 RAM 包装层位于 BSD 许可的 `rtl`，Cyclone V `5CSEBA6U23I7`，顶层 `sys_top`。保留原约束，在工作副本中让 VGA 的 `plane_ram_0` 分别通过显式关联和 `.*` 接入同一个 `clk_a`。归域的 4,437 个寄存器、全部 1,523 条 CDC 路径，以及 RTL、诊断和验收结果逐项一致。
- 对照 **109 个固定 SV/VHDL 工程配置**，原有路径、时钟归域、诊断内容和验收结论一致。4 个配置的既有诊断顺序有差异。
- 只读 DMG 验证原生 Qt 和 CLI 的通配正例、位宽错误、默认值和 Template MiSTer。包内 CLI 重新验证 ao486 的两种接线及 Cam2DVI 原有报告。DMG 和压缩包的定向 JSON 一致，镜像完整性、应用本地临时签名及 SHA-256 均验证通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "$PWD/mixed-vhdl-wildcard-packages"
```
