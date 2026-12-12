# 保留 Tcl 时钟对象的声明身份

基线为本地提交 `f649253`，OpenCDC 0.96.1、Strict CDC 策略 114。最小工程先保存时钟 A，再用 `create_clock` 替换同名声明。旧的 `get_clocks` 集合及从中取出的对象被重新绑定到更新后的 A。根据旧集合计算成员数或读取周期时，条件错误执行排他分组。提前提交给分析器的分组也使用了更新后的时钟。基线因此漏掉 A 到 B 的跨域路径，Strict CDC 仍因重定义警告返回 5。

策略 115 让已确认的 Tcl 时钟成员保留具体声明的身份。时钟重定义会使旧成员失效，即使新旧声明使用同一个物理引脚。集合计数、列表操作和时间属性保留待核验状态。已经用旧对象声明的分组、时序例外、I/O 参考时钟和生成时钟主时钟在建域时重新核对身份。新的查询可以选择替换后的声明。重定义无关时钟时，保存的成员仍有效。身份仅用于分析内部，原 JSON 和工程格式继续适用。

回归覆盖异引脚替换、同引脚换周期、虚拟时钟、嵌套选择、读入后解析的最大延时，以及原有输入延迟和生成时钟主时钟。保存的对象与按名称重新查询的对象均有明确的验收用例。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`。顶层为 `a5gx_mistvga_top`，器件为 Arria V `5AGXFB3H4F35C4`。临时副本以以下片段替换原板级异步分组，其他 HDL 和 SDC 保持原样。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set saved [lindex [get_clocks clk_50] 0]
set_clock_groups -logically_exclusive -group $saved -group [get_clocks pci_clk]
create_clock -name clk_50 -period 21 [get_ports clkin_50_top]
```

策略 114 报告 259 条 CDC 路径。策略 115 恢复 51 条关系未知的 `clk_50` 到 `pci_clk` 路径，在第 2 行记录旧集合诊断，在第 3 行继续记录重定义。原有 259 条路径的指纹、时钟端点和关系保持一致。两版退出码均为 3。

对比固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 均与策略 114 基线一致。两版的 `CDC-UNDRIVEN` 均为 2,856 条。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过。更新了 CRLF 和分层约束单测，核对原有端点以及新增的声明身份，完整 CTest 932 项全部通过。用只读 DMG 中的 CLI 与 Cocoa GUI 验证 16 个专项用例。TGZ 完整解包通过，解包后应用通过本地 ad hoc 签名校验，CLI 和 Cocoa GUI 独立复测了失效分组用例。两个安装文件均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-clock-declaration-identity-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-clock-declaration-identity-packages"
```
