# 延迟展开时保留已确认的物理时钟

基线为本地提交 `b2a475d`，OpenCDC 0.96.1、Strict CDC 策略 117。BUFR 工程先保存带 `-include_generated_clocks` 的物理查询，再在原输出引脚声明 17 ns 的显式时钟。基线从新声明重新展开旧查询，时钟级 false path 和排他组分别掩盖同一条到 B 的输出跨域。用旧查询读取 `PERIOD` 时，最大延时限值也错误采用了 17 ns。查询跨多位端点并因一个位尚未确认而延迟筛选时，基线同样会改绑已确认的另一位。

策略 118 在延迟筛选和展开派生时钟前，分别保存能确认的各位物理时钟。尚未确认的端点和派生时钟展开仍在建域后求值。原时钟被替换时，约束报告旧集合失效，受影响的跨域保留在报告中，依赖它的最大延时限值保持未知。新查询可以选中替换时钟。正例还验证未确认的总线位后来绑定到 19 ns 的时钟，以及仍有效的 40 ns BUFR 时钟展开到后来声明的 80 ns 派生时钟。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`，顶层 `a5gx_mistvga_top`，器件 Arria V `5AGXFB3H4F35C4`。保留原 HDL 和三份 SDC，在临时工程副本追加以下四行。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set endpoint [get_pins -compatibility_mode {u_ssram_pll|altpll_component|auto_generated|generic_pll1~PLL_OUTPUT_COUNTER|divclk}]
set saved [get_clocks -include_generated_clocks -of_objects $endpoint -filter {NAME == pll_override}]
create_clock -name pll_override -period 19 $endpoint
set_output_delay -clock $saved 0 [get_ports {lpci_ad[0]}]
```

策略 117 把 `lpci_ad[0]` 的延时绑定到 `pll_override`，新增一条从 `pci_clk` 到该时钟的输出误报。策略 118 在临时 SDC 第 4 行报告 `CON-TCL-CLOCK-COLLECTION`，保留原 PCI 输出延时，误报消失。310 条寄存器跨域路径逐项一致，两版退出码均为 3。

对比固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 均与策略 117 基线一致。两版的 `CDC-UNDRIVEN` 均为 2,856 条。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建，本机完整 CTest 932 项全部通过。挂载只读 DMG 后，在包内命令行和原生 Cocoa 界面复核九个专项用例。TGZ 完整解包，在解包后的命令行和 Cocoa 界面复测失效查询。两个安装包校验了 arm64 架构、应用的本地 ad hoc 签名及 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-deferred-physical-seeds-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-deferred-physical-seeds-packages"
```
