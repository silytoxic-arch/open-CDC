# macOS ALTPLL 生成时钟波形

基线是本地提交 `ee7a262` 和 Strict CDC 策略 176，本阶段升级至策略 177。内置 ALTPLL 模型依照 `clkN_phase_shift` 的皮秒值和 `clkN_duty_cycle` 的百分比，从实际输入参考边沿求出配置波形。倒相的参考路径使用上游下降沿。生成时钟的 `-edges` 可以复用这组输出边沿。 [ALTPLL IP Core User Guide](https://www.intel.com/programmable/technical-pdfs/683732.pdf#page=42)

占空比以实数保存，确保 50 和 75 等整数在属性提取时保留数值。非法相移或占空比触发 `CLK-VENDOR-WAVEFORM` 并阻断严格验收。仅有标称输入周期时，报告保留输出周期和频率。输出相位的绝对定位需要已知的输入波形。这里推导的是配置波形，器件相位步长、锁定和板级时序仍由 Quartus 核验。

## 复现与回归

CLI 专项用例以 10 ns 输入和 1 ns 上升沿核对 2.083 ns 相移、25% 占空比和倍频，同时对照 75% 占空比、负相移、倒相输入和仅有标称周期的输出。负用例分别传入带多余字符的相移和非法占空比，并检查后续边沿生成约束。

基线因派生时钟采用标称边沿而阻断严格验收。候选的倍频输出及下游派生时钟均报告 `{3.083 4.333}` ns。倒相、二分频输出报告 `{3.5 18.5}` ns。无已知输入波形的输出保留 10 ns 周期。两个非法配置都保留频率信息，派生边沿保持待核验。

## 原始工程

使用 MiSTVGA 固定提交 `6de2899da398524183b22484d996498793a50589` 的 Arria V GX 工程，顶层 `a5gx_mistvga_top`，器件 `5AGXFB3H4F35C4`，保留原始 SDC。工程中的 `u_ssram_pll` 接收 100 MHz 参考时钟。输出 `clk[0]` 用于外部 SSRAM，`clk[1]` 驱动控制器并配置了 2083 ps 相移。 [工程许可](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE) · [PLL 配置](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/rtl/a5gx_ssram_pll.v) · [原始 SDC](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/a5gx_mistvga.sdc)

基线的 `clk[1]` 仅有 10 ns 周期。候选的波形为 `{2.083 7.083}` ns，388 个寄存器归属该输出。外部 `ssram_clk_out` 由 `clk[0]` 派生并获得 `{0 5}` ns 波形。两版均报告 329 条跨域和 4 个未解析时钟寄存器。

CSI2Rx 对照沿用固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937` 的 `ov13850_demo`，使用原始 XDC、随项目提供的 MIG 仿真网表及块内存 XCI。两版均报告 346 条跨域和 124 条警告，时钟分析、跨域判定和建议 SDC 一致。 [原始工程与许可记录](stage-macos-xci-block-memory-width.md)

```sh
opencdc analyze MiSTVGA/fpga/a5gx/a5gx_mistvga.qpf --require-clean --quiet --json mistvga.json --suggest-sdc mistvga.sdc
opencdc analyze ov13850-netlist.ocdc.json --require-clean --quiet --json report.json --suggest-sdc suggested.sdc
```

按 `tools/ci/sv-corpus.sh` 和 `tools/ci/vhdl-corpus.sh` 对照 109 个工程配置的严格验收结果。六个配置补全了波形，涉及 MiSTVGA、DE2-115、SERV DE0-Nano 和三个 BrianHG-DDR3 演示配置。内置 ALTPLL 源文件更新同时引起了生成文件名和行号的变化。两版的严格验收结论、建议 SDC、跨域路径标识和路径判定一致。两版均有 2,830 条 `CDC-UNDRIVEN` 诊断。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误，应用版本为 0.96.1。专项 CTest 通过 367 项，完整 CTest 通过 996 项。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/altpll-waveform-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/altpll-waveform-packages"
```

DMG 镜像完整性检查通过。两个发布包均通过应用签名、arm64 架构、系统 Tcl 链接和 SHA-256 校验。包内 GUI 通过原生 Cocoa 模式的 ALTPLL 验收及消息搜索、延迟列表和取消测试。包内 CLI 通过完整 Strict CDC 验收脚本。
