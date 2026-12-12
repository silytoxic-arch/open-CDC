# 保留失效 Tcl 时钟分组影响的跨域路径

基线为本地提交 `8b96728`，OpenCDC 0.96.1、Strict CDC 策略 115。最小工程有 A 到 B 和 B 到 C 两条跨域路径。单组约束包含保存的 A 和仍有效的 B。在同名 A 被重定义后，基线报告旧成员已失效，继续用剩余的 B 作为完整分组，并省略了两条路径。两组用例中，基线丢弃失效的 A，将受影响的 A 到 B 关系留给工程的 `assume_sync`，路径也因此消失。两种情况下 Strict CDC 均仍有阻断项。

策略 116 将失效集合可能选中的时钟标记为待核验成员，并继续评估嵌套筛选。原来的名称仍存在时，用它限定可能受影响的时钟。名称消失时保留更广的可能范围。旧分组只能给出待核验的关系。对于可能由该分组分隔的时钟对，分析器会保留跨域路径，即使工程选择了假定同步。可验证的独立分组继续按原规则生效，和失效集合无关的时钟对沿用工程策略。标量时间查询和 I/O 约束仍要求有效的原始成员。

回归包括单组补集、异步组、两组的假定同步、嵌套筛选保留与过滤掉的对象、同一物理源上用不同名称替换、独立分组以及使用新查询的正例。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`。顶层为 `a5gx_mistvga_top`，器件为 Arria V `5AGXFB3H4F35C4`。临时副本用以下片段替换原板级异步分组，其他 HDL 和 SDC 沿用原工程。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set saved [get_clocks clk_50]
set_clock_groups -logically_exclusive -group [concat $saved [get_clocks pci_clk]]
create_clock -name clk_50 -period 21 [get_ports clkin_50_top]
```

基线有 55 条路径，策略 116 有 310 条。恢复的 255 条路径都涉及 `pci_clk`，关系均为未知。其中 194 条从 `pci_clk` 到 `clk_100`，51 条从 `clk_50` 到 `pci_clk`，4 条从 `clk_100` 到 `pci_clk`，另有 6 条从 `pci_clk` 到收发器输出时钟。原有 55 条路径的指纹、时钟端点和关系一致。两版的工程退出码均为 3。

对比固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 均与策略 115 基线一致。两版的 `CDC-UNDRIVEN` 均为 2,856 条。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，932 项 CTest 全部通过。用只读挂载的 DMG 中的 CLI 和 Cocoa GUI 验证 8 个专项用例。TGZ 完整解包通过，解包后应用通过本地 ad hoc 签名校验，CLI 与 Cocoa GUI 独立复测了假定同步用例。两个安装文件均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-stale-clock-groups-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-stale-clock-groups-packages"
```
