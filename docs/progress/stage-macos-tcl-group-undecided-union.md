# 在完整时钟分组内确认筛选成员

基线为本地提交 `f476d55`，OpenCDC 0.96.1、Strict CDC 策略 127。最小工程用 `PERIOD > 0` 筛选没有已知周期的推导时钟 `mystery_clk`，然后把结果与显式选择的 B 和 `mystery_clk` 合并。基线确认了最终组成员与时钟关系，同时把第一个候选误报为无匹配。Strict CDC 返回 5。

策略 128 把待确认的候选保留到组级求值。第二次查询明确选择 `mystery_clk` 后，同组成员已确定。最小工程返回 0，时钟关系及 CDC 结果一致。若第二次查询只选择 B，A 到 B 的互斥关系仍成立，A 到 `mystery_clk` 的跨域及其未知关系仍会报告。全待定集合报告筛选成员待核验。可以确定为空的查询仍报告 `CON-UNMATCHED`。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`，顶层 `a5gx_mistvga_top`，器件 Arria V `5AGXFB3H4F35C4`。临时项目保留原 HDL 和三份 SDC，并追加以下约束。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set pending [get_clocks -filter {MASTER_CLOCK == pci_clk} clk_50]
set combined [add_to_collection $pending [get_clocks clk_50]]
set_clock_groups -asynchronous -group $combined -group [get_clocks clk_100]
```

基线在追加约束第三行误报无匹配。策略 128 确认 `clk_50` 的分组成员资格，该行的误报消除。两版均因原有其他阻断项返回 3，时钟分析和完整 CDC 数据逐项一致，包括 310 条寄存器跨域路径和零条输出跨域。

固定 SystemVerilog 与 VHDL 语料的 109 个原始工程配置完成对比。诊断、时钟分析、CDC 报告、验收结果和建议 SDC 均与策略 127 一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误。本机 CTest 932 项全部通过。四个专项配置的时钟分析和完整 CDC 报告均与基线一致。

只读挂载 DMG 后，使用包内命令行、Cocoa 界面和 HTML 报告复核四个专项场景。TGZ 完整解包后以命令行和 Cocoa 界面再次复核同组查询确认成员的场景。两个安装包均核对 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^unit\.Clock PERIOD filters compare numbers and preserve unknown periods$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-group-undecided-union-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-group-undecided-union-packages"
```
