# 保留 Tcl 时钟查询的未知结果

基线为本地提交 `27775b0`，OpenCDC 0.96.1、Strict CDC 策略 111。最小工程在时钟 A 与 B 之间有一条寄存器跨域路径。约束先请求 `get_clocks -include_generated_clocks A`，再用 `get_collection_size`、`query_collection` 或 `get_clock_info -period` 查询该集合。基线无法在读约束时完成查询，返回空值。根据空值执行的排他分组使 A 到 B 的跨域从报告中消失。原有查询诊断仍然阻断 Strict CDC。

策略 112 将未知结果传给 Tcl 条件、列表操作和循环。在列表长度无法确认时暂停相关操作。用 `list` 显式封装的元素仍占一个位置，外层可核对长度或读取其他已知成员。真实空集合继续返回零。尚未确认的生成时钟波形和占空比也保留未知状态。延迟到建域之后读取的 `get_clock_info -period` 可以为最大延时提供限值，前提是最终选择唯一且周期可验证。该限值按读取查询时的时间单位换算。

## 真实工程复现

从 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 导入 `fpga/a5gx/a5gx_mistvga.qpf`。顶层为 `a5gx_mistvga_top`，器件为 Arria V `5AGXFB3H4F35C4`。在临时副本中替换原板级 SDC 的一条异步分组命令，同时保留其他约束和 HDL。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set clocks [get_clocks -include_generated_clocks clk_50]
if {[llength [query_collection -list_format $clocks]] == 0} {
    set_clock_groups -logically_exclusive -group clk_50 -group pci_clk
}
```

基线只报告 259 条路径。策略 112 把条件标记为 `CON-TCL-DEFERRED-CONDITION`，恢复 51 条关系未知的 `clk_50` 到 `pci_clk` 路径。已有 259 条路径的指纹、时钟端点和关系逐项相同。两个版本的工程退出码均为 3。

对比固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 均与策略 111 基线一致。两版的 `CDC-UNDRIVEN` 均为 2,856 条。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，931 项 CTest 全部通过。只读挂载 DMG 后，包内 CLI、HTML 和原生 Cocoa 应用对 15 种约束写法给出相同的验收结果。正例包括可证明为空的集合、含未知成员但长度已知的外层列表，以及以 10,000 ps 表示的已验证最大延时。DMG 与 TGZ 的 arm64 程序、本地 ad hoc 签名、随包文档和 SHA-256 均已核对。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-query-result-proof-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-query-result-proof-packages"
```
