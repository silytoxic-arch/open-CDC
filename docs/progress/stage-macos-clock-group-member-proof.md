# 核对时钟分组的确定成员与可能成员

基线为本地提交 `6153457`，OpenCDC 0.96.1、Strict CDC 策略 106。最小工程将 A 和周期未知的 `mystery_clk` 按 `PERIOD > 0` 筛选到第一组，同时在第二组明确写入 B 和 `mystery_clk`。基线静默丢弃第一组里的可能成员，按互斥关系省略 A 到 B 的跨域，Strict CDC 返回 0。

策略 107 检查可能成员是否造成组间重叠，跳过有潜在重叠的声明。分组互不重叠时，沿已验证的主时钟关系核对时钟对的所有可能组别。单组声明中，组成员与组外时钟分离，组外身份也须能确认。可能出现异步与互斥分组冲突时，相关时钟对保持未知。有效的同组显式成员可消除筛选产生的同组不确定性。[AMD UG835 时钟分组](https://docs.amd.com/r/2024.2-English/ug835-vivado-tcl-commands/set_clock_groups)

未确定的分组诊断标明原约束位置及示例时钟，同时将时钟分组建议留待复核。最小复现中，策略 107 报告 `CON-GROUP-UNRESOLVED`，保留 A 到 B 路径并返回 5。

## 回归与工程复现

- CLI 回归覆盖可能与确定成员重叠、两个可能成员重叠、单组、多个已确定的组、可能的异步与互斥冲突，以及按名称确认或排除成员。单组复现同时验证项目的同步假定仍保留有分组时序疑点的路径。
- Taxi 和 Corundum 使用已固定的 HDL、约束、PCIe IP 配置及板级目标。分别在工程副本中用 `PERIOD > 0` 筛选 `fpga.pcie_user_clk` 和第一路 GT 发送时钟作为第一组，第二组明确选择同一个 GT 发送时钟。原始工程语料另外执行基线对比。[原始工程配置](stage-macos-pcie-user-clock-config.md)

| 工程副本 | 基线路径 | 策略 107 路径 | 恢复的方向和数量 |
| --- | --- | --- | --- |
| Taxi ADM PCIE 9V3 | 586 | 603 | PCIe → GT 8 条，GT → PCIe 9 条 |
| Corundum ZCU106 | 187 | 215 | PCIe → GT 15 条，GT → PCIe 13 条 |

恢复后，两个副本的 CDC 报告与相应原始工程逐项一致。两个副本仍有原有的严格验收阻断项，退出码分别为 5 和 3。另对比 109 个原始工程配置，诊断、时钟分析、CDC 报告、严格验收判定和建议 SDC 与策略 106 基线一致。

## 本地构建与安装包

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，931 项 CTest 全部通过。安装包验证使用只读挂载的 DMG，运行其中的 CLI 和原生 Cocoa GUI，并校验两个包中的 arm64 程序、应用本地签名、安装文档及 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/clock-group-filter-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/clock-group-filter-packages"
```
