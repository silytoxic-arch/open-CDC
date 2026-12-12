# 保存显式时钟实际匹配的查询端点

基线为本地提交 `711f6ba`，OpenCDC 0.96.1、Strict CDC 策略 122。最小工程用寄存器时钟引脚查询根时钟 A。后续分别在查询的分支声明 X、在原根引脚声明 ROOT，并把 A 用作虚拟时钟。失效分组在基线只能找回 ROOT 的范围。在 `assume_sync` 下，ROOT 到 B 的输出跨域仍在，X 到 B 被漏掉。

策略 123 在解析显式时钟声明时，把查询端点按实际匹配的时钟保存。保存后的对象经过索引、遍历或合并仍保留这些端点。同一个声明可由多个端点选中，集合仍计为一项。带筛选的查询只保存符合条件的成员及其端点。时钟失效后，原声明源与原查询引脚都参与确定待核验范围。仍有效的声明继续保持原成员身份。

最小用例恢复 X 到 B 的路径，原有 ROOT 到 B 的路径照常报告。专项回归还覆盖同时查询两个分支、先筛选掉另一个声明、取成员后重新查询、集合合并、排除原周期和原声明仍有效的情形。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`，顶层 `a5gx_mistvga_top`，器件 Arria V `5AGXFB3H4F35C4`。临时副本启用 `assume_sync`、去掉板级异步分组并追加以下约束。原 HDL、其余板级约束和另外两份 SDC 保留。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set branch [get_pins {u_dvi_tx_top|fabric_clk}]
set saved [get_clocks -of_objects $branch]
set_clock_groups -logically_exclusive \
    -group [get_clocks $saved -include_generated_clocks -filter {PERIOD < 21}] \
    -group [get_clocks -regexp {.*[.]clkout$}]
create_clock -name FABRIC -period 17 -add $branch
create_clock -name clk_50 -period 19
create_clock -name ROOT -period 23 [get_ports clkin_50_top]
```

基线报告 16 条寄存器跨域路径。策略 123 恢复 4 条从 `FABRIC` 到 DVI 收发器 `ch[0].clkout` 的路径，时钟关系均为未知。原有路径的指纹、时钟端点与分析字段一致。两版退出码均为 3。

固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置完成对比。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 均与策略 122 一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建，本机完整 CTest 932 项全部通过。

只读挂载 DMG，在包内命令行和原生 Cocoa 界面复核 11 个专项用例。完整解压 TGZ 后分别运行命令行和 Cocoa 界面，复测源引脚与查询分支分别替换的用例。两个包均核对 arm64 架构、应用的本地 ad hoc 签名及 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-declared-clock-endpoints-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-declared-clock-endpoints-packages"
```
