# 保留名称查询执行时的时钟声明范围

基线为本地提交 `2402d57`，OpenCDC 0.96.1、Strict CDC 策略 118。在最小工程中，`get_clocks data_*` 执行时只有虚拟时钟 `data_old`。后续在输入引脚声明 `data_new` 后，旧查询被重新展开，导致 `set_false_path` 掩盖 `data_new` 到 B 的输出跨域。通配符、正则、忽略大小写的模式、属性筛选以及当时无匹配的筛选均可复现。基线在这五个用例中返回 0。

策略 119 为名称查询记录执行时的声明顺序上限。普通模式、正则和忽略大小写的匹配在建域后也遵守这一范围。已确认的派生展开起点保留声明身份。后续声明的时钟可经新查询选中，建域后从 HDL 推导的时钟及显式请求的派生关系仍可参与选择。变化也适用于旧查询在 Tcl 中读取周期、在分组中使用和作为端口延时参考。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`，顶层 `a5gx_mistvga_top`，器件 Arria V `5AGXFB3H4F35C4`。保留原 HDL 和三份 SDC，在临时工程副本中追加以下内容。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set endpoint [get_pins -compatibility_mode {u_ssram_pll|altpll_component|auto_generated|generic_pll1~PLL_OUTPUT_COUNTER|divclk}]
create_clock -name probe_reference -period 23
set saved [get_clocks probe_* -filter {PERIOD < 20}]
create_clock -name probe_override -period 19 $endpoint
set_output_delay -clock $saved 0 [get_ports {lpci_ad[0]}]
```

基线将 `lpci_ad[0]` 的延时绑定到 `probe_override`，新增一条从 `pci_clk` 到该时钟的输出误报。策略 119 在临时 SDC 第 5 行报告查询无匹配，保留原 PCI 输出延时，误报消失。两版均报告 310 条寄存器跨域路径，逐项一致，退出码均为 3。

对比固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置。时钟分析、CDC 路径、建议 SDC 及通过与阻断判定一致，两版的 `CDC-UNDRIVEN` 均为 2,856 条。SNES MiSTer 和 DE2-115 的原有诊断顺序有变化。BrianHG DDR3 的 CV 单层、DECA 双层和 DECA HWREGS 配置各新增两条 `CON-UNMATCHED`，对应原 SDC 中互为反向的 false path。这些命令引用的 `u_I2C_HDMI_Config|mI2C_CTRL_CLK|q` 无法匹配当前时钟模型，三个配置的路径、建议 SDC 和阻断判定保持一致。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建，本机完整 CTest 932 项全部通过。四个解析单测核对新保留的查询对象、名称以及声明顺序上限。专项回归涵盖保存后新增声明、替换派生展开起点、端口时钟参考、最大延时周期及仍可找到的 HDL 推导时钟。

只读挂载 DMG，在包内命令行和原生 Cocoa 界面复核 15 个专项用例。另行完整解压 TGZ，从解压路径运行命令行和 Cocoa 界面，复测旧通配查询。两个包均验证 arm64 架构、应用的本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-named-clock-snapshots-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-named-clock-snapshots-packages"
```
