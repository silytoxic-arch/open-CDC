# 校验生成时钟的源引脚和主时钟查询

基线为本地提交 `e2c0827`，OpenCDC 0.96.1、Strict CDC 策略 109。最小工程的参考引脚可以经过已知的反相时钟 P，也可以经过另一条含有非二进制值、无法完整追踪的支路。用约束把该参考引脚驱动的分频器输出声明为生成时钟 G。基线在 `-master_clock P -divide_by 2` 下报告 20 ns 周期和 `[0, 10]` 波形，判定 P 和 G 同步，省略了 P 到 G 的跨域路径。

策略 110 下，显式指定且连通的主时钟 P 继续出现在报告中。分频给出 20 ns 名义周期，波形留空，并发出 `CON-GENERATED-WAVEFORM`。P 到 G 的跨域关系为 `unknown`，即使工程启用 `assume_sync` 也会保留这条路径。若约束用 `-edges` 指定波形，则周期也保持未知。物理对象集合仍有未解析的端点时，`-master_clock [get_clocks -of_objects …]` 发出 `CON-UNMATCHED` 并保留未知主时钟。Tcl 的周期条件和最大延时只接收已验证的周期。完整的反相路径正例继续给出波形并通过 Strict CDC。

## 真实工程复现

从 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 导入 `fpga/a5gx/a5gx_mistvga.qpf`，顶层为 `a5gx_mistvga_top`，器件为 Arria V `5AGXFB3H4F35C4`。保留原有 HDL 和三份 SDC，在副本中添加下面这份约束，用 LED 输出承载主时钟查询探测。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set suspect [get_pins -compatibility_mode {u_scaler|u_ascal|avl_reset_na|clk}]
set sources [concat [get_ports clkin_50_top] $suspect]
set master [get_clocks -of_objects $sources]
create_generated_clock -name generated_probe -source [get_ports clkin_50_top] -master_clock $master -divide_by 2 [get_ports {user_led[0]}]
```

基线为探测时钟选择 `clk_50` 并填入 40 ns。策略 110 的 `CON-UNMATCHED` 指出 `a5gx_mistvga_top.u_scaler.u_ascal.avl_clk` 未解析，主时钟和周期均保持未知。修复后的探测副本与原工程的 CDC 报告逐项一致，共 310 条路径。两版的原工程和探测副本均返回退出码 3。

对比固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 与策略 109 基线逐项一致，`CDC-UNDRIVEN` 均为 2,856 条。

## 本地构建与安装包

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过。931 项 CTest 全部通过，包括显式主时钟、基于边沿的波形、物理对象查询、Tcl 周期约束和完整源路径。 从只读挂载的 DMG 启动包内 CLI 与 Cocoa GUI，五种约束写法的 Strict CDC 结果一致。DMG 与 TGZ 均核对了 arm64 二进制、应用的本地 ad hoc 签名、随包文档和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/generated-clock-source-proof-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/generated-clock-source-proof-packages"
```
