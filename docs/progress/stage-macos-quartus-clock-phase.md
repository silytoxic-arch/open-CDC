# Quartus 生成时钟的相位与时间偏移

基线为本地提交 `ae4691c`，版本 OpenCDC 0.96.1。旧版把 `-phase` 和 `-offset` 判为未知选项，丢弃生成时钟声明。最小用例的反相参考时钟经二分频后，周期为 20 ns。90° 相位增加 5 ns，−500 ps 偏移使总平移为 4.5 ns。Icarus Verilog 13.0 仿真记录 12.5 ns 上升、22.5 ns 下降和 32.5 ns 再上升。Strict CDC 策略 17 的报告复现这些边沿，验收退出码从 5 变为 0。[Quartus create_generated_clock](https://docs.altera.com/r/docs/683432/26.3/quartus-prime-pro-edition-user-guide-scripting/create_generated_clock-quartus-sdc)

`-phase` 按生成周期换算角度，`-offset` 叠加绝对时间，两者统一移动波形的每个边沿。主时钟周期、波形、生成时钟偏移和 `-edge_shift` 的无后缀时间字面量遵循 Quartus `set_time_format -unit`，分析和报告以 ns 表示。使用 `-unit ps` 重现时，旧版把 10,000 ps 误报为 10,000 ns，候选报告 10 ns。已换算为 ns 的 LPF 与 nextpnr 导入保持原值。边沿平移后会检查有限性和顺序。无法确定基准波形时保留已知周期并报告严格验收阻断项。此计算使用约束声明和可用波形，板级到达时间仍由 STA 验证。[Quartus set_time_format](https://docs.altera.com/r/docs/683432/26.3/quartus-prime-pro-edition-user-guide-scripting/set_time_format-quartus-sdc_ext)

## macOS 验证

- Release 构建使用 macOS 15.3.1 ARM64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**859/859 项 CTest** 通过。CLI 与 Qt 用例覆盖组合相移、负角度分数、单位转换、边沿选择、无可用基准波形及无效参数。正常用例的下游时钟使用已平移的波形，周期和边沿通过 JSON 逐项验证。
- MiSTVGA 固定提交 `6de2899da398524183b22484d996498793a50589`，Arria V GX `5AGXFB3H4F35C4`，顶层 `a5gx_mistvga_top`，仓库许可证为 VGA 源文件列出 BSD 条款。独立用例从原 DDR3 PLL 仿真参数读取 100 MHz 参考、1,876 ps 周期、1,407 ps 相移和 50% 占空比。同一波形分别以 270° 和 1.407 ns 写入最小工程，两个报告均给出 1.876 ns 周期以及 1.407、2.345 ns 边沿。原始板级工程的 841 个已归域寄存器、316 条 CDC 路径和已有的验收阻断项均与基线一致。[MiSTVGA 原始 PLL 参数](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/ip/ssram/memory/synthesis/submodules/memory_mem_if_ddr3_emif_0_pll0.sv#L57)
- SystemVerilog 和 VHDL 语料的 **109 个工程配置**已对比。时钟模型、CDC 路径和验收结论全部一致，`CDC-UNDRIVEN` 均为 2,860 项。四个配置的诊断顺序发生变化，诊断集合一致。
- macOS ARM64 DMG 和 tar.gz 的 CLI 与本机构建逐字节一致，两种包均通过 SHA-256 校验。DMG 通过本地签名验证。原生 Cocoa Qt 验收与包内 CLI 的八个用例一致，并用安装包重跑 MiSTVGA 参数用例、原始 MiSTVGA 及 Cam2DVI 默认配置。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/clock-phase-packages"
```
