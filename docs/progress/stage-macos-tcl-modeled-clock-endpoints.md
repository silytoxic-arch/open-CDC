# 保存厂商模型时钟的查询端点

基线为本地提交 `7762e24`，OpenCDC 0.96.1、Strict CDC 策略 121。最小 BUFR 工程把分频四倍后得到的 40 ns 时钟保存在 `get_clocks -of_objects [get_pins q_reg/C]`，并以 `PERIOD > 30` 筛选待展开的分组。随后 `br/O` 被 17 ns 的 `BRnew` 接管，旧名称 `top.br.O` 被虚拟时钟复用。基线报告旧集合失效，只把虚拟时钟列为可能成员，因而在 `assume_sync` 下漏掉 `BRnew` 到 B 的输出跨域。

策略 122 将确认时钟身份的查询端点和经验证的属性保存在成员中。取索引、遍历或合并集合时继续保留这些信息。同一时钟由多个端点选中时仍计为一个成员。合并的记录使用各次观测一致的属性值。失效查询沿原引脚或网络找到当前时钟，旧属性用于筛选是否可能受分组影响，结果继续按待核验关系报告。

专项回归覆盖直接分组、按原周期筛选、取单个成员、Tcl 与 Quartus 遍历、预筛选、延迟展开、排除原周期，以及两个分支的共同选择和单独选择。修复恢复 `BRnew` 到 B 的输出跨域。筛选器排除 40 ns 时，该用例保持无输出跨域。分支用例可恢复已选择的单侧或双侧路径。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`，顶层 `a5gx_mistvga_top`，器件 Arria V `5AGXFB3H4F35C4`。临时副本启用 `assume_sync`、去掉板级异步分组并追加以下约束。原 HDL、其余板级约束和另外两份 SDC 保留。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set endpoint [get_pins -compatibility_mode {u_ssram_pll|altpll_component|auto_generated|generic_pll1~PLL_OUTPUT_COUNTER|divclk}]
set saved [get_clocks -of_objects $endpoint]
set old_name [get_clock_info -name [lindex $saved 0]]
set selected [get_clocks $saved -include_generated_clocks -filter {PERIOD < 9}]
set_clock_groups -logically_exclusive -group $selected -group [get_clocks pci_clk]
create_clock -name pll_override -period 19 $endpoint
create_clock -name $old_name -period 21
set_output_delay -clock ssram_clk_out 0 [get_ports {lpci_ad[0]}]
```

原 PLL 为 10 ns。基线因旧属性缺失，将三对时钟列入待核验分组，其中一对在 `lpci_ad[0]` 形成 `pci_clk` 到 `ssram_clk_out` 的输出报告。策略 122 用保存的 10 ns 排除该分组选择，应用工程配置的同步假定，输出报告从一条变为零条。把筛选改为 `PERIOD <= 10` 时，三对时钟仍保留待核验关系。两版的 14 条寄存器路径逐项一致，退出码均为 3。

对比固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 均与策略 121 一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建，本机完整 CTest 932 项全部通过。

只读挂载 DMG，在包内命令行和原生 Cocoa 界面复核 12 个专项用例。完整解压 TGZ 后分别运行命令行与 Cocoa 界面，复测 BUFR 周期筛选。两个包均核对 arm64 架构、应用的本地 ad hoc 签名及 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-modeled-clock-endpoints-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-modeled-clock-endpoints-packages"
```
