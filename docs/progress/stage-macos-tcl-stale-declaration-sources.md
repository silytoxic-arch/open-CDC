# 保留失效时钟声明的物理目标

基线为本地提交 `834df6b`，OpenCDC 0.96.1、Strict CDC 策略 119。最小工程先把时钟 A 保存为排他分组成员。时钟 X 随后接管 A 的原始引脚，另一条声明又把 A 用作虚拟时钟。基线只按名称查找可能的分组成员，因而把 X 到 B 的跨域交给项目的 `assume_sync`，结果没有报告该路径。两版均报告旧集合失效。

策略 120 在替换声明时保留其原始物理目标。分析失效分组时，把原目标上的现有时钟和复用旧名称的时钟都作为可能成员。如果原目标的时钟追踪尚未解析，保留更宽的可能范围。失效分组涉及的路径仍按未知关系报告。有效筛选和独立确认的排他分组继续生效。

专项回归覆盖普通和索引查询、`all_clocks`、物理引脚查询、两种替换顺序、多个原目标、新名称与推导时钟、同名新声明位于另一个活跃引脚、过滤与独立分组，以及没有物理目标的虚拟时钟。

对照用例中，A 的原名称消失但原引脚可追踪。基线按所有时钟估算可能成员，报告了三条路径。策略 120 把待核验范围限定在接管原引脚的 X，报告 X 到 B 的路径。Y 到 B 和 B 到 C 继续按工程的 `assume_sync` 处理。

另用含 `1'bx` 可选分支的时钟复用器复核原目标无法追踪的情况。两版均报告 `CLK-UNRESOLVED`。策略 120 保留可能受失效分组影响的 C 到 B 路径，时钟关系说明指向分组位置。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`，顶层 `a5gx_mistvga_top`，器件 Arria V `5AGXFB3H4F35C4`。临时副本启用 `assume_sync` 并用以下片段替换板级异步分组，原 HDL、其余板级约束和其他两份 SDC 继续使用。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set saved [get_clocks clk_50]
set_clock_groups -logically_exclusive -group $saved -group [get_clocks pci_clk]
create_clock -name clk_board_replacement -period 20 [get_ports clkin_50_top]
create_clock -name clk_50 -period 21
```

基线报告 14 条路径。策略 120 恢复 51 条从 `clk_board_replacement` 到 `pci_clk` 的路径，关系均为未知。原有 14 条路径的指纹、时钟端点、关系及其他分析字段一致。报告中 12 条原有路径的顺序编号因新路径插入而变化。两版均无输出跨域，工程退出码均为 3。

对比固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 均与策略 119 基线一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建，本机完整 CTest 932 项全部通过。

只读挂载 DMG，使用包内命令行和原生 Cocoa 界面复核 13 个专项用例。另行完整解压 TGZ，在解压路径复测原引脚被替换的用例。两个包均验证 arm64 架构、应用的本地 ad hoc 签名及 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-stale-declaration-sources-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-stale-declaration-sources-packages"
```
