# 验证 I/O 延迟筛选得到唯一参考时钟

基线为本地提交 `48d67f8`，OpenCDC 0.96.1、Strict CDC 策略 105。最小工程已有两条有效的 I/O 延迟，输入相对于 B 被 A 捕获，输出由 A 驱动并相对于 B 采样。追加的两条延迟用 `PERIOD > 0` 从 A 和周期未知的 `mystery_clk` 中选参考时钟。基线静默排除后者，改用 A 覆盖两条旧约束。输入及输出跨域都从报告中消失，Strict CDC 返回 0。

策略 106 使用时钟查询中已确认和未确定的成员核对唯一性。未确定成员会使后续延迟保持待解析，诊断记录该命令和候选时钟，先前有效的 I/O 延迟继续参与分析。至少两个成员已确定时继续报告多时钟错误。回归覆盖无确定成员、同时指定参考引脚、按名称排除未知成员，以及两个已确定成员。明确排除未知成员后，两条新延迟正常应用。[AMD UG835 输入延迟](https://docs.amd.com/r/en-US/Vivado-Design-Suite-Tcl-Command-Reference-Guide-UG835/set_input_delay) · [AMD UG835 输出延迟](https://docs.amd.com/r/2022.2-English/ug835-vivado-tcl-commands/set_output_delay)

最小复现中，策略 106 在输入和输出约束处各报告一条 `CON-UNMATCHED`。报告恢复了 B 到 A 的输入跨域和 A 到 B 的输出跨域，Strict CDC 返回 5。

## 真实工程

- CSI2Rx 固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937`，顶层 `ov13850_demo`，器件 `xc7k325tffg900-2`。使用仓库 `ov13850_demo.xpr` 及其原始 `genesys2.xdc`。该工程对 HDMI 输出延迟使用按 `IS_GENERATED` 与 `MASTER_CLOCK` 筛选的 PLL 时钟。对比中，PLL 输出为约 1.351 ns，两条延迟的诊断及工程验收结果一致。[上游许可证](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/LICENSE)
- Taxi 和 Corundum 使用已固定的原始 HDL、板级约束及 PCIe IP 配置。复现片段在工程副本中给 PTP 指示灯输出增加一条明确参考时钟约束，随后用板级时钟与周期未知的 GT 接收时钟进行筛选，尝试替换此约束。[原始工程配置](stage-macos-pcie-user-clock-config.md)

| 工程 | PTP 输出 | 探测到的未知成员 | CDC 路径 | Strict CDC 退出码 |
| --- | --- | --- | --- | --- |
| Taxi ADM PCIE 9V3 | `user_led_g[0]` | 首路 GT `rx_clk` | 603 | 5 |
| Corundum ZCU106 | `led[7]` | `phy1` 的 `gt_rxusrclk2` | 215 | 3 |

策略 106 在两个副本的替换约束处各增加一条 `CON-UNMATCHED`，指向相应的 GT 时钟。两个副本的完整 CDC 报告逐项一致。另核对 CSI2Rx 的 66 条 CDC 路径和两条原始 HDMI 输出延迟。

对比固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置。诊断、时钟分析、CDC 报告、严格验收判定和建议 SDC 与策略 105 基线一致。

## 本地构建与安装包

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过。更新两项原有周期筛选回归，使其分别验证可以确定的数值匹配和仍有不确定成员的查询。931 项 CTest 最终全部通过。在只读挂载的 DMG 中用 CLI 和原生 Cocoa GUI 复验四个用例，核对 arm64 程序、应用本地签名、安装文档及两个包的 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/io-delay-filter-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/io-delay-filter-packages"
```
