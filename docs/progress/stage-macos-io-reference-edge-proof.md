# 校验 I/O 延迟的时钟端点和参考沿

基线为本地提交 `0d03d9b`，OpenCDC 0.96.1、Strict CDC 策略 108。最小工程的参考引脚可选反相时钟 A，也可选一条尚无法完全追踪的分支。已有输入延迟以 B 为参考，已有输出延迟也以 B 为参考。后续延迟用显式 `-clock A -reference_pin` 或 `get_clocks -of_objects` 从该端点选择时钟。基线在这两种情况下都用已知分支替换先前的约束，输入和输出跨域均从报告中消失。

策略 109 检查参考引脚的时钟追踪是否完整，即使同时声明了时钟名也须能验证参考沿。物理对象查询和嵌套查询保留尚未解析的端点。选中唯一已知时钟时仍会核对该端点，并在涉及未解析分支时报告诊断。前一条已验证的延迟继续参与 CDC。完整追踪可由显式时钟区分多个已知分支。参考沿还按已验证的反相路径计算。

最小用例在两种写法下均恢复了 B 到 A 的输入跨域与 A 到 B 的输出跨域，新增输入和输出延迟各一条 `CON-UNMATCHED`。回归还覆盖隐式参考、按名称过滤的嵌套选择及可验证的参考引脚。

## 真实工程复现

MiSTVGA 使用提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`。顶层为 `a5gx_mistvga_top`，器件为 Arria V `5AGXFB3H4F35C4`。从原生工程导入并保留原有 HDL 和三份 SDC。在副本中追加一份 SDC，从 50 MHz 时钟端口和 `u_scaler|u_ascal|avl_reset_na|clk` 选择时钟，尝试替换 `lpci_ad[0]` 的既有输入与输出延迟。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

策略 108 将探测用的两条延迟绑定到 `clk_50`，产生一条输出时钟误报。策略 109 在两个命令处各报告一条诊断，指向 `a5gx_mistvga_top.u_scaler.u_ascal.avl_clk`。探测副本的 CDC 报告与原工程逐项一致，共 310 条 CDC 路径和 0 条输出跨域。两个版本的退出码均为 3。

```tcl
set suspect [get_pins -compatibility_mode {u_scaler|u_ascal|avl_reset_na|clk}]
set sources [concat [get_ports clkin_50_top] $suspect]
set ref [get_clocks -of_objects $sources -filter {NAME == clk_50}]
set_input_delay -clock $ref 0 [get_ports {lpci_ad[0]}]
set_output_delay -clock $ref 0 [get_ports {lpci_ad[0]}]
```

对比固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置。诊断、时钟分析、CDC 报告、严格验收判定和建议 SDC 与策略 108 基线一致。

## 本地构建与安装包

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，931 项 CTest 全部通过。只读挂载 DMG 后，用包内 CLI 和原生 Cocoa GUI 校验四种参考时钟写法。两个包的 arm64 程序、应用本地签名、安装文档和 SHA-256 均已核对。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/io-clock-edge-proof-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/io-clock-edge-proof-packages"
```
