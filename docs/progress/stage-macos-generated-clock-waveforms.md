# 计算生成时钟的边沿波形

基线为本地提交 `446a571`，构建 OpenCDC 0.96.1。旧版遇到 `-edges` 和 `-edge_shift` 时会报告不支持，并将生成时钟的周期设为主时钟周期。最小用例的主时钟周期是 10 ns，波形为 2 ns 上升和 8 ns 下降。选择 `{1 3 5}` 并施加 `{1 -1 2}` ns 偏移后，三个边沿分别位于 3、11 和 24 ns，生成时钟周期为 **21 ns**。

Strict CDC 策略 **13** 按主时钟的周期和波形寻址三个边沿，逐项加入偏移，再使用前两个时间作为上升沿和下降沿，并以第三个减去第一个得到周期。生成的波形可用于下一级边沿映射，`get_property PERIOD` 与时钟分析共用边沿计算。偏移后先后顺序错误、缺少主周期及互斥选项均会阻断验收。声明的主时钟省略波形时使用 SDC 默认值。推断时钟缺少波形时，诊断会标明零相位和半周期的名义假设，选择下降沿时提示需要核实占空比。波形描述用于周期、边沿和约束建模，板级时序仍由 STA 验证。[AMD 边沿偏移示例](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Example-Three-Duty-Cycle-Change-and-Phase-Shift-with-edges-and-edge_shift-Options) · [AMD create_clock](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/create_clock)

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release CTest **850/850** 通过。测试覆盖正负偏移、带时间单位的偏移、重复引用同一主时钟边沿、多级波形、反相、无效索引和互斥选项。
- Fuxi 固定提交 `5588a4db18298a8a5ff2c3373446b46047ec7439`，GPL-3.0，顶层 `SoC`。原始 `timing.xdc` 第 7 行为配置 Flash 的 `clk_sck` 指定 `{3 5 7}` 和三个 7.5 ns 偏移。Clocking Wizard 的 XCI 指定对应输出为 20 MHz、零相位和 50% 占空比。周期从旧版报告的 50 ns 更正为 **100 ns**，输出边沿为 **57.5 ns 和 107.5 ns**。1,134 个寄存器的归域结果及 1 条 CDC 路径与基线一致，原先的未支持告警由名义波形诊断取代。[Fuxi 原始 XDC](https://github.com/MaxXSoft/Fuxi/blob/5588a4db18298a8a5ff2c3373446b46047ec7439/soc/soc.srcs/constrs_1/new/timing.xdc#L7)
- 与前一版本对比了 **109** 个 SystemVerilog 和 VHDL 配置。验收结论全部一致，`CDC-UNDRIVEN` 均为 2,860 项。Fuxi 的告警从 8 项减为 7 项，另有 3 个配置的诊断条目顺序发生变化，诊断集合一致。
- 本机打包生成 `OpenCDC-0.96.1-macos-arm64.dmg` 和 `OpenCDC-0.96.1-macos-arm64.tar.gz`。验证了两种包的 SHA-256、ARM64 架构及 CLI 与 Qt 应用，DMG 中的应用通过本地代码签名验证。安装包内的 CLI 重跑了 Fuxi、Cam2DVI 和 Template_MiSTer。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/generated-waveform-packages"
```
