# macOS 级联分频建议与启动边沿

基线为本地提交 `11d9e4e`。分析器可能先发现下游时钟。旧版沿发现顺序导出，在三级翻转分频复现中把第二级和第三级的第一个上升沿都回读为 10 ns，实际发生在 30 ns。三条使用下降沿或反相时钟的支路没有生成约束。

建议 SDC 先定义上游分频器，再让下游使用本次成功导出的精确波形。对于初始为高的上游分频器，时钟在首次上升之前发生的下降沿通过 `-edges` 和 `-edge_shift` 表达。反相路径使用已验证的上游 Q 引脚作为边沿参考。Quartus 建议为边沿偏移显式指定纳秒。 [Vivado 生成时钟边沿](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Example-Three-Duty-Cycle-Change-and-Phase-Shift-with-edges-and-edge_shift-Options) · [Quartus `create_generated_clock`](https://docs.altera.com/r/docs/683432/25.3/quartus-prime-pro-edition-user-guide-scripting/create_generated_clock-quartus-sdc)

上游只能建议分频比时，下游仍需要独立的边沿证据。输入时钟周期未知时，带 `TODO` 的基础时钟声明也按依赖顺序输出。上游分频声明因目标不明确或会改变已有约束而暂缓时，其依赖项也进入人工复核。Strict CDC 策略沿用 249。

## 独立仿真与 SDC 回读

Icarus Verilog 13.0 驱动周期 10 ns 的主时钟。表中的时刻相对于第一个主时钟上升沿。默认模式和 Quartus 皮秒模式下，回读均确认了七个生成时钟的周期、边沿和主时钟关系。

| 分频输出 | 周期 | 首个上升沿、随后下降沿 |
|---|---:|---:|
| 初始为高的第一级翻转 | 20 ns | 10 ns、20 ns |
| 初始为高的第二级翻转 | 40 ns | 30 ns、50 ns |
| 初始为低的第三级翻转 | 80 ns | 30 ns、70 ns |
| 第一级下降沿驱动的翻转 | 40 ns | 0 ns、20 ns |
| 第一级反相后驱动的翻转 | 40 ns | 0 ns、20 ns |
| 初始状态为 `2'b11` 的计数器高位 | 40 ns | 20 ns、40 ns |
| 计数器高位下降沿驱动的翻转 | 80 ns | 0 ns、40 ns |

未知的上游初始电平与会改变已有互斥分组的名称均有负例。用 Sipeed 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16` 的 Cam2DVI `cmos_8_16bit.v` 加独立时钟采样封装复测，异步分频控制提示和一条跨域路径均在回读后保留。 [Cam2DVI 原始工程及许可证](stage-sdc-clock-group-continuation.md)

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
iverilog -g2012 -s tb -o sim.vvp top.v tb.v
vvp sim.vvp
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 182 个用例及 3,005 条断言，覆盖上游初始为低和初始为高、反相参考引脚、主时钟排序、未知启动状态及上游声明暂缓。

完整 CTest 通过 1,052 项，用时 47.64 秒。只读挂载 DMG 后，包内 CLI、HTML、Cocoa 和 SDC 回读通过两种约束模式及四组对照。200 时钟 JSON 对照、800 时钟关系矩阵和桌面后台导出通过。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `0e60c49d098ec414a972ad8ae7f7b985dc4faf80b28a11664c54a0563f995235`。

## 固定工程对照

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置与 Cam2DVI 整板。排除运行和启动时间后，110 项的分析 JSON、诊断顺序和退出码一致。109 项的建议 SDC 也逐字节一致，另外一项仅调整审查注释。

Tang Nano 20K 的 NESTang 工程来自 Sipeed 固定提交 `e23949a0a77381b94960cbc4e97a7c5e5ba8d222`，芯片为 Gowin GW2AR-18C，顶层为 `NES_Tang20k`。使用原始 `nestang/nes.gprj` 及其工程约束。候选建议先提示检查 `sclk`，并为六个依赖时钟指出这个上游问题。两版的可执行 SDC 命令、49 条 CDC 路径和诊断顺序一致。 [NESTang 工程和验证范围](stage-77.md)
