# macOS Diamond LPF 时钟来源

基线为 `50a2e99`，Strict CDC 策略为 265。Diamond 的 `FREQUENCY` 与 `PERIOD` 为现有信号指定时序要求。时钟名、周期和原始行号继续来自 LPF。直接连通的主输入别名，以及带固定反馈和可验证参考输入的 ECP5 `EHXPLLL` 输出，可以保留已证实的来源关系。预期周期必须与 LPF 一致，级联关系必须能追溯至物理输入。普通 SDC `create_clock` 仍按其自身声明解释。 [Diamond 约束参考](https://manualzz.com/doc/o/nfpgm/lattice-3.4-help-diamond-help-constraints-reference-guide)

ECP5 PLL 关系核验覆盖已启用输出、默认输出分频选择、固定模式，以及反馈输出到 `CLKFB` 的连通证据。动态相位、动态输出使能、反馈不匹配及周期冲突仍需要单独证据。输出相位和占空比仍由器件时序模型核验。 [ECP5 PLL 技术说明](https://www.latticesemi.com/api/document/download?id=50465#page=38) · [Project Trellis 固定配置生成器](https://foss-fpga-tools.googlesource.com/prjtrellis/%2B/24f9eea37a5775afadefd783b3aa1eda1ab78cfa/libtrellis/tools/ecppll.cpp)

Colorlight 整板仍使用 GPL-3.0 的 `bbawj/fpga-web` 提交 `ed4bd598986f767e80843a0399f815a6d265e94e`。器件为 ECP5-25K、CABGA256、速度等级 7，顶层为 `top`，配置为 `SYNTHESIS=1`、`DEBUG=1`、`TCP_ECHO_EN=0`。原始 LPF 中的 `_clk_gen/buf_CLKI` 可回溯至板上 `clk_25mhz`，PLL 的 `sysclk` 和 `sysclk90` 均为 8 ns。寄存器时钟解析为 492/492。内部跨域项从 120 条减至 118 条，消除的是 PLL 启动状态送到 `top.init_wait_done` 和 `top.init_counter` 的两条路径。其余 118 条保留原指纹。输出跨域项从 4 条减至 2 条，留下两条 SPI 输出跨域结果。原 LPF 第 10 行的 `spiclk` 仍要求 8 ns，HDL 的 PLL 配置对应 19.2 ns。第 83、84 行仍提示转发引脚的边沿需核验。整板严格验收退出码为 5。 [原始 LPF](https://github.com/bbawj/fpga-web/blob/ed4bd598986f767e80843a0399f815a6d265e94e/pinout.lpf#L4-L20) · [原始 PLL 配置](https://github.com/bbawj/fpga-web/blob/ed4bd598986f767e80843a0399f815a6d265e94e/rtl/clk_gen.sv#L37-L99)

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
opencdc analyze colorlight.ocdc.json --quiet --require-clean --json colorlight.json --html colorlight.html --suggest-sdc colorlight.sdc
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向用例覆盖直接输入别名、两个 PLL 输出、由 LPF 先声明下游时钟的级联 PLL、相同频率独立源、周期冲突、错误反馈、动态相位、动态使能和普通 SDC 时钟。

完整 CTest 通过 1,089 项。只读挂载的 arm64 DMG 通过映像校验和应用签名核验。包内 CLI 和 Cocoa 界面复核了 Colorlight 的 PLL 来源、保留的 SPI 周期冲突和整板阻断状态。安装包 SHA-256 为 `adda2ed97dd5a0961c6804d64490c7c3e040a6a2ed673411cc793e0b26cfd666`。

最终 CLI 和基线对照了 110 个固定工程配置。归一化时间与策略版本后，106 份报告完全相同。f32c、Microwatt、Serv ULX3S 和 ULX3S ZX Spectrum 的四份报告仅因内置 EHXPLLL 模型文本更新而改变原语来源位置。按相同模型声明核验位置后，四份报告逐项一致。全部 110 项的退出码、诊断顺序及建议 SDC 一致。
