# 校验时钟分组和时序例外的物理成员

基线为本地提交 `99a6441`，OpenCDC 0.96.1、Strict CDC 策略 110。最小工程的 `ref_pin` 可由时钟 A 驱动，也可选择含非二进制值的分支。基线把 `get_clocks -of_objects [get_ports ref_pin]` 当作已确定的 A。排他分组因此省略 A 到 B 的寄存器路径，时钟级 `set_false_path`、`set_max_delay -datapath_only` 和路径级 false path 则把它标成异步。

策略 111 把未解析物理端点的时钟视为可能成员。已知的名称、端点和属性过滤继续参与分组。无法确定是否分组隔离的时钟对保留其跨域路径，并报告 `CON-GROUP-UNRESOLVED`，即使工程设置了 `assume_sync`。时序例外应用已确认的时钟成员，并以 `CON-UNMATCHED` 指出未解析的物理端点。

回归包含原始和嵌套物理查询、单组补集、时钟和寄存器路径例外、发射沿例外及数值最大延时。同一例外显式选中 A 且还包含未解析查询时，A 的例外仍有效。完整参考引脚的排他分组正例通过 Strict CDC。

## 真实工程复现

从 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 导入 `fpga/a5gx/a5gx_mistvga.qpf`。原工程顶层为 `a5gx_mistvga_top`，器件为 Arria V `5AGXFB3H4F35C4`。在临时副本中以以下分组替换原板级 SDC 的一条异步分组命令，其余约束和 HDL 继续使用原输入。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set suspect [get_pins -compatibility_mode {u_scaler|u_ascal|avl_reset_na|clk}]
set sources [concat [get_ports clkin_50_top] $suspect]
set_clock_groups -logically_exclusive -group [get_clocks -of_objects $sources] -group [get_clocks pci_clk]
```

策略 110 把 `clk_50` 和 `pci_clk` 判为排他，报告 259 条路径。策略 111 指出 `a5gx_mistvga_top.u_scaler.u_ascal.avl_clk` 未解析，恢复 51 条关系未知的 `clk_50` 到 `pci_clk` 路径。原有 259 条路径的指纹、时钟端点和关系逐项相同。两个版本均返回退出码 3。

对比固定 SystemVerilog 和 VHDL 语料中的 109 个原始工程配置。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 均与策略 110 基线一致。两版的 `CDC-UNDRIVEN` 均为 2,856 条。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，931 项 CTest 全部通过。只读挂载 DMG 后，包内 CLI、HTML 和原生 Cocoa 应用对九种约束写法给出相同的验收结果。DMG 与 TGZ 的 arm64 程序、本地 ad hoc 签名、随包文档和 SHA-256 均已核对。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/timing-clock-query-proof-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/timing-clock-query-proof-packages"
```
