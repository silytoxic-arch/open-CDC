# 保留失效时钟分组的筛选依据

基线为本地提交 `9caac60`，OpenCDC 0.96.1、Strict CDC 策略 120。最小工程把原时钟 A 放进待展开的时钟分组，随后让 17 ns 的 X 接管原引脚，并用虚拟时钟复用 A 的名称。原来的 A 周期为 7 ns。基线只用现有时钟属性筛选可能成员，`NAME == A` 和 `PERIOD < 10` 都丢掉了原引脚上的跨域。两个用例均报告旧集合失效，但在 `assume_sync` 下漏报路径。

策略 121 分别保留失效声明与现有时钟的候选属性。原声明的名称、类型和可验证的主时钟周期分别参与筛选。串联条件始终在同一份属性记录上求值。原周期无法确认的生成时钟保留待核验状态。失效集合中的可能成员用于保留跨域检查，依赖旧属性的最大延时仍报告缺少可验证的限值。

回归覆盖原名称、原周期、物理时钟属性、现有替换时钟、两侧都排除的筛选、串联筛选、真实派生关系与最大延时限值。派生展开会加入真正的后代，筛选过的生成时钟保持已经确认的成员状态。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`，顶层 `a5gx_mistvga_top`，器件 Arria V `5AGXFB3H4F35C4`。临时副本启用 `assume_sync` 并用下列片段替换板级异步分组。其余板级约束、其他两份 SDC 和原 HDL 继续使用。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set saved [get_clocks clk_50]
set_clock_groups -logically_exclusive \
    -group [get_clocks $saved -include_generated_clocks -filter {NAME == clk_50}] \
    -group [get_clocks pci_clk]
create_clock -name clk_board_replacement -period 20 [get_ports clkin_50_top]
create_clock -name clk_50 -period 21
```

基线报告 14 条路径。策略 121 恢复 51 条从 `clk_board_replacement` 到 `pci_clk` 的路径，关系均为未知。两版的原有 14 条路径按指纹核对，时钟端点、关系和分析字段一致。两版工程退出码均为 3。

固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置完成对比。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 均与策略 120 一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 尚待修复的 BUFR 查询

用 [CLI 回归文件](../../tests/cli/RunAcceptance.cmake) 生成的 `tcl_modeled_clock.v` 构造补充用例。保存由 BUFR 驱动的 `get_clocks -of_objects [get_pins q_reg/C]`，用 `PERIOD > 30` 展开分组。随后在 `br/O` 声明 17 ns 的 `BRnew`，并把原名称 `top.br.O` 用作 19 ns 的虚拟时钟。策略 121 报告集合失效，仍只把虚拟时钟纳入分组范围。默认报告策略显示 `BRnew` 到 B 的输出跨域，在 `assume_sync` 下该路径尚未恢复。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建，本机完整 CTest 932 项全部通过。

只读挂载 DMG，在包内命令行和原生 Cocoa 界面复核 11 个专项用例。TGZ 完整解包后复测旧名称筛选。两个包均核对 arm64 架构、应用的本地 ad hoc 签名与 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-stale-clock-filter-origins-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-stale-clock-filter-origins-packages"
```
