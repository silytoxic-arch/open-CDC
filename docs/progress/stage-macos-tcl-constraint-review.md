# 从 Strict CDC 审查未求值的 Tcl 约束

基线为本地提交 `62ed6a8`，OpenCDC 0.96.1、Strict CDC 策略 112。分析报告保留了受未求值 Tcl 条件影响的跨域路径，但只将该条件归入通用分析警告。导出的建议 SDC 仍会为这些时钟生成可执行的时钟组，在有可识别分频器时也会生成派生时钟声明。

策略 113 新增验收项 `unresolved-tcl-constraints`。Qt 的 Strict CDC 报告可打开按此验收项筛选的消息，并跳转到相应的 SDC/XDC 源行。CLI 的 HTML 报告链接到同一组诊断中的第一条，JSON 记录验收项代码与数量。未求值的 Tcl 集合、操作数、值或条件会触发复核。建议 SDC 对生成时钟和时钟组给出复核提示，并继续为缺少约束的主输入时钟保留周期占位建议。

最小工程使用相同 HDL 分别读取已知集合与延迟求值的集合。两份工程各保留同一条跨域路径。已知条件下仍生成分频器、时钟组和主输入建议。延迟条件下保留主输入建议，并从 GUI 与 HTML 验证跳转到第 5 行。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`。顶层为 `a5gx_mistvga_top`，器件为 Arria V `5AGXFB3H4F35C4`。使用策略 112 阶段的临时约束副本，将原板级异步分组替换为以下 Tcl 片段，其余约束与 HDL 沿用原始工程。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set clocks [get_clocks -include_generated_clocks clk_50]
if {[llength [query_collection -list_format $clocks]] == 0} {
    set_clock_groups -logically_exclusive -group clk_50 -group pci_clk
}
```

两个版本的 310 条 CDC 路径及诊断逐项相同，退出码均为 3。策略 112 建议一条可执行的异步分组，覆盖 `clk_50`、`clk_100`、`pci_clk` 和 `hdmi_refclk`。策略 113 在建议中给出复核提示，HTML 的验收项链接至第 2 行的两条 Tcl 诊断中的第一条。

对比固定 SystemVerilog 和 VHDL 语料中的 109 个原始工程配置。CDC 报告、时钟分析、诊断、建议 SDC 和验收通过或阻断的结论均一致。已有 2,856 条 `CDC-UNDRIVEN` 诊断。三个已阻断配置把原有诊断归入新的验收项，分别是 Taxi ADM PCIe 9V3 的 212 条、Corundum ZCU106 的 92 条和 Taxi KC705 的 22 条。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，932 项 CTest 全部通过。只读挂载 DMG 后，用包内 CLI 与 Cocoa 应用分别验证已知条件和待核验条件，核对 HTML 诊断链接、GUI 消息筛选、源行定位和建议 SDC。DMG 与 TGZ 的 arm64 程序、随包文档、本地 ad hoc 签名和 SHA-256 均通过验证。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-constraint-review-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-constraint-review-packages"
```
