# 解析 I/O 延迟的参考引脚

基线为本地提交 `ce31229`，OpenCDC 0.96.1。旧构建跳过带有 `-reference_pin` 的输入和输出延迟。现在两个命令都可以引用单个顶层端口位或内部引脚位。显式指定的时钟必须到达该引脚。Vivado XDC 可以省略 `-clock`，此时参考引脚必须唯一确定时钟及边沿。Quartus SDC 要求显式时钟。 [Vivado 输入延迟](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/set_input_delay) · [Vivado 输出延迟](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/set_output_delay) · [Quartus 参考引脚检查](https://docs.altera.com/r/docs/683243/26.3/quartus-prime-pro-edition-user-guide-timing-analyzer/check-timing?contentId=arL9x~XbGcWqBNXgEtiwMw)

CDC 使用参考引脚的实际极性来归域。经过反相的时钟会转换为源时钟的相反边沿。`-add_delay` 可以保留不同引脚上的约束，覆盖判断保留引脚身份，包括连接到同一时钟网的不同寄存器引脚。找不到相关时钟时报告 `CON-UNMATCHED`，引脚或边沿存在歧义时报告 `CON-PARSE`。无效约束不参与归域。 [Quartus 输入延迟](https://docs.altera.com/r/docs/683432/26.3/quartus-prime-pro-edition-user-guide-scripting/set_input_delay-quartus-sdc?contentId=afI1cSuXys8PEWaDspdDgg) · [Quartus 输出延迟](https://docs.altera.com/r/docs/683432/26.3/quartus-prime-pro-edition-user-guide-scripting/set_output_delay-quartus-sdc?contentId=cDH0WHI1oS~jfjKxeRSHhQ)

针对没有寄存器负载的转发引脚，解析使用已有时钟定义和追踪结果，并沿连线与反相器回查。时钟传播延迟、相位时差和 STA 校验仍由静态时序工具处理。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3，项目告警作为错误。Release CTest **793/793**。用例覆盖转发时钟反相、下降沿、内部引脚、多时钟歧义、异步输出、错误连线，以及 Quartus 覆盖语义。数据引脚不会创建新时钟。
- 在 verilog-ethernet 提交 `77320a9471d19c7dd383914bc049e02d9f4f1ffb` 的 DE2-115 工程副本中补充单独的 SDC。目标为 Cyclone IV E `EP4CE115F29C7`，顶层 `fpga`。使用实际的 8 ns 转发时钟 `enet0_tx_clk_125m` 和端口 `ENET0_GTX_CLK` 为 `ENET0_TX_DATA[0]` 增加一条输出延迟。旧构建报告不支持，当前构建接受该约束。改用 `CLOCK_50` 后报告 `CON-UNMATCHED`。四次对照的 CDC 数据一致，均为 16 条路径和零条输出跨域。原工程中 16 条涉及 `-rise_to` 或 `-fall_to` 的诊断仍存在。
- 对照上一安装包的 **107 个固定真实工程配置**。所有配置的诊断、RTL、展开、时钟、CDC 及汇总字段一致。
- 从只读挂载的 DMG 运行 arm64 CLI 和 Qt 应用，七个 Strict CDC 用例的通过状态和阻断原因一致。压缩包 CLI 与 DMG CLI 的报告一致，比较时忽略启动时间和运行耗时。已校验 DMG 完整性、应用本地临时签名和两份包的 SHA-256。
- 从 DMG 运行 Cam2DVI 原工程与 Gowin 网表的对照。与上一构建相比，诊断、展开、时钟、CDC 和 Strict CDC 结果一致，包含 20 个时钟、7,006 个归域寄存器和 226 条 CDC 路径。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/reference-pins-packages"
```
