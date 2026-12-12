# 使用已确认成员计算组合时钟周期

基线为本地提交 `0c21350`，OpenCDC 0.96.1、Strict CDC 策略 128。最小工程先通过物理端口筛选排除全部时钟，再将这个空结果与已声明的 A 合并。基线无法读取 A 的 10 ns 周期，`set_max_delay` 保持未解析，A 到 B 的跨域关系为未知，Strict CDC 返回 5。

策略 129 将已确认没有成员的物理筛选视为成功解析的空集合。组合结果中的 A 提供 10 ns 的周期，报告记录最大延时，A 到 B 按已有最大延时语义识别为异步，最小工程返回 0。专项用例还核对最小周期、最大周期、嵌套展开后按 ps 读取唯一时钟、全部为空以及显式请求了缺失时钟。最后两种情况保留未解析的最大延时和可见的跨域。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`，顶层 `a5gx_mistvga_top`，器件 Arria V `5AGXFB3H4F35C4`。临时项目保留原 HDL 和三份 SDC，并追加以下约束。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set excluded [get_clocks -of_objects [get_ports clkin_50_top] -filter {PERIOD < 1}]
set combined [concat $excluded [get_clocks pci_clk]]
set limit [get_property -min PERIOD $combined]
set_max_delay -datapath_only $limit -from [get_clocks pci_clk] -to [get_clocks clk_100]
```

基线在追加约束第四行报告未解析的最大延时。策略 129 报告 30 ns 的最大延时。工程已有时钟分组，时钟关系和完整 CDC 数据逐项一致，包括 310 条寄存器跨域路径和零条输出跨域。两版均因工程内其他既有阻断项返回 3。

固定 SystemVerilog 与 VHDL 语料的 109 个原始工程配置完成对比。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 均与策略 128 一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误。本机 CTest 932 项全部通过。

只读挂载 DMG 后，使用包内命令行、Cocoa 界面和 HTML 报告复核五个专项场景。TGZ 完整解包后使用命令行和 Cocoa 界面复核嵌套查询的 10,000 ps 延时。两个安装包均核对 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-period-empty-members-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-period-empty-members-packages"
```
