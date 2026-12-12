# macOS 部分越界读取与 CDC 依赖

基线为本地提交 `8847610` 和 Strict CDC 策略 175，本阶段升级至策略 176。固定的 packed Verilog 多位读取按声明方向映射源位和结果位，部分越界时保留有效位并将超出的位视为未知。可达的固定越界继续阻断 Strict CDC。VHDL 切片要求两个边界均有效，已证明的无效边界会报告整个读取错误。 [IEEE 1800-2017 第 11.5.1 节](https://fpga.mit.edu/6205/_static/F25/documentation/1800-2017.pdf#page=281) · [IEEE 1076-2008 第 8.5 节](https://faculty-web.msoe.edu/johnsontimoj/Common/FILES/VHDL_2008.pdf#page=126)

按位追踪、指纹及协议核验使用同一有效范围。上界或下界需要调整时，分析单独记录索引偏移，以保留窄位宽地址和有符号负地址的含义。时钟读取可以沿有效位定位时钟，并保留部分越界诊断。固定的无效读取仍参与诊断，因此部分越界结果在用于下游常量证明时按不确定值处理。可变地址和非二进制地址继续按保守依赖处理。

## 复现

Verilog 读端通过模块端口接收固定索引 3，并从一组四位数据读取两位。基线报告四位跨域，候选报告一位跨域和一条 `CDC-INDEX-OUT-OF-RANGE`。两版均阻断严格验收。用 Icarus Verilog 13.0 验证了递增和递减范围、两种索引运算、负索引、未知位填充，以及单个位和未知邻位的实际采样。

CLI 回归覆盖跨层固定地址、静态越界、时钟有效位和越界邻位，以及 VHDL 无效切片。寄存器位回归进一步核对物理源位、目的位、完全越界、未知索引和同一索引下两种读取运算的区别。

438 项专项 CTest 和 996 项完整 CTest 全部通过。

```sh
opencdc analyze partial-read.ocdc.json --require-clean --quiet --json partial-read.json
iverilog -g2012 -s testbench -o packed-directions.vvp packed-directions-tb.sv
vvp packed-directions.vvp
```

## 原始工程

使用 CSI2Rx 提交 `582f870d31404f58fffa557459b4c0dbd9b85937` 的 `ov13850_demo`，器件 `xc7k325tffg900-2`。对照使用原始 XDC、随项目提供的 MIG 仿真网表及原始块内存 XCI。 [原始工程与许可记录](stage-macos-xci-block-memory-width.md)

OV13850 两版均报告 346 条 CDC 路径、124 条警告和 320 条未知时钟关系跨域，时钟报告和建议 SDC 一致。两版的严格验收均以退出码 5 阻断。

MiSTVGA 使用固定提交 `6de2899da398524183b22484d996498793a50589` 的 Arria V GX Quartus 工程，顶层 `a5gx_mistvga_top`，器件 `5AGXFB3H4F35C4`，保留原始 SDC。其 ALTPLL 输出总线宽七位，内置模型提供五个时钟位。保留低位后，可以识别实际使用的 `clk[1]`。工程 RTL 将该位配置为 100 MHz、2083 ps 相移。分析恢复了 388 个寄存器的时钟归属，未解析寄存器从 392 个降到 4 个，报告的跨域从 310 条增至 329 条。候选模型提供频率和时钟来源，2083 ps 相移的板级时序仍由 Quartus 核验。两版严格验收均以退出码 3 阻断。 [原工程许可](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE) · [PLL 配置](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/rtl/a5gx_ssram_pll.v) · [原始 SDC](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/a5gx_mistvga.sdc)

109 个工程配置的前后验收结论和退出码一致，两版均报告 2,830 条 `CDC-UNDRIVEN`。MiSTVGA 的建议 SDC 增加一条省略自动派生时钟的注释，原有建议命令一致。TangNano Nestang、ao486 和 Corundum 保留相同的 CDC 结果，RTL 报告随索引算术合并更新。

```sh
opencdc analyze ov13850-netlist.ocdc.json --require-clean --quiet --json report.json --suggest-sdc suggested.sdc
opencdc analyze MiSTVGA/fpga/a5gx/a5gx_mistvga.qpf --require-clean --quiet --json mistvga.json --suggest-sdc mistvga.sdc
```

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误，应用版本为 0.96.1。

DMG 与 TGZ 均通过完整性、签名、原生 arm64、系统 Tcl 链接、完整 CLI 回归和 SHA-256 校验。两个包内的 Cocoa 应用都显示了复现用例的越界验收阻断项。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/partial-indexed-read-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/partial-indexed-read-packages"
```
