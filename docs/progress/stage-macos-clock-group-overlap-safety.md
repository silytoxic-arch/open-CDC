# 保留潜在分组重叠影响的路径并核对继承关系

基线为本地提交 `f6309e6`，OpenCDC 0.96.1、Strict CDC 策略 107。开启 `assume_sync` 时，已有的潜在重叠用例仍报告分组诊断并阻断验收，但 A 到 B 的路径从报告中消失。另一个用例中，派生时钟和主时钟共享同一个不确定分组。基线把两者的组别当成可以独立变化，报告了实际无法由该声明分开的路径。

策略 108 在分析潜在重叠时保留能受该声明影响的时钟对。这些时钟对继续参加 CDC 检查。独立的已确定分组继续按自身证据求值。分析主时钟继承时，每种有效组别记录其来源时钟。两端继承同一个来源时采用相同的组别，并检查更近的分配是否会覆盖继承结果。

最小 A 到 B 用例从 0 条路径恢复为 1 条待复核路径。共用主时钟的用例从 1 条跨域报告恢复为结构上可确认的同步关系。两个用例均保留分组诊断，严格验收返回 5。CLI 回归还覆盖两组同时包含同一个可能成员、不受声明影响的时钟对、另一条已确定的分组声明，以及派生时钟上更近的直接分配。

## 工程复现

Taxi 和 Corundum 沿用策略 107 的工程副本和上一阶段的潜在重叠分组片段，对其启用 `assume_sync` 并比较两个版本。原始 HDL、约束、器件、PCIe 配置和复现片段见前两阶段记录。[原始工程配置](stage-macos-pcie-user-clock-config.md) · [分组复现](stage-macos-clock-group-member-proof.md)

| 工程副本 | 基线路径 | 策略 108 路径 | 恢复的路径关系 |
| --- | --- | --- | --- |
| Taxi ADM PCIE 9V3 | 25 | 42 | 7 条未知，10 条由原有路径例外判为异步 |
| Corundum ZCU106 | 1 | 29 | 10 条未知，18 条由原有路径例外判为异步 |

恢复的路径均位于 `fpga.pcie_user_clk` 和所选 GT 发送时钟之间。原有路径按指纹和两端时钟逐项核对，报告中的路径编号及结构编号随新增路径更新。两个工程副本的 Strict CDC 退出码均为 5。

对比固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置。诊断、时钟分析、CDC 报告、严格验收判定和建议 SDC 与策略 107 基线一致。

## 本地构建与安装包

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，931 项 CTest 全部通过。使用只读挂载的 DMG 运行包内 CLI 和原生 Cocoa GUI，验证四种分组情形，并核对两个包的 arm64 程序、应用本地签名、安装文档和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/clock-group-overlap-safety-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/clock-group-overlap-safety-packages"
```
