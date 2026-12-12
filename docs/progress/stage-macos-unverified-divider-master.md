# macOS 分频时钟的参考源核验

本阶段以提交 `d04e7fd` 为基线，将 Strict CDC 从策略 177 升级至 178。分频时钟找不到唯一可追踪的参考源时，仍保留结构上的时钟域和可用的标称周期。边沿推导、周期查询与依赖这些查询的 Tcl 约束都要求已验证的参考源。显式时钟组继续保留已有的跨域关系。

## 原始工程与复现

MiSTVGA 固定在 `6de2899da398524183b22484d996498793a50589`。工程使用 Arria V GX 器件 `5AGXFB3H4F35C4`，顶层 `a5gx_mistvga_top`，沿用原始 QPF 和 SDC。DVI 封装将单比特 `pll_refclk` 接到两位 `tx_pll_refclk`，生成的 PHY 配置选择第 1 位，Verilog 端口扩展使该位固定为 0。工程配置的 1,250 Mbps 线速和 10 位并行宽度仍给出标称 125 MHz。官方接口定义区分 TX PLL 参考输入和 TX 并行时钟输出。 [工程许可](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE) · [DVI 封装](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/ip/dvi/dvi_tx_top.v#L138-L148) · [PHY 配置](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/ip/dvi/tmds_tx_phy.v#L29-L53) · [Intel HDMI IP 接口手册](https://cdrdv2-public.intel.com/704458/ug_hdmi-21-2-19-6-1-683798-704458.pdf#page=33)

基线的小型复现虽然报告 `CLK-UNRESOLVED`，仍用 8 ns 标称周期生成了 16 ns 的派生时钟及 `{0 8}` ns 边沿。另一个按比例生成的 16 ns 周期在 Tcl 中被用作有效最大延迟。策略 178 将 PHY 的 8 ns 和按比例生成的 16 ns 标为标称值。边沿生成约束报告 `CON-GENERATED-WAVEFORM`，最大延迟报告 `CON-TIMING-UNRESOLVED-LIMIT`。在正确接通所选位的对照用例中，两条派生时钟以及 16 ns 最大延迟均可用于约束，严格验收通过。

MiSTVGA 的 385 个 TX 时钟寄存器仍保留在结构域，329 条 CDC 路径与 4 个未解析时钟寄存器的报告计数一致。报告把 8 ns 标记为标称值，并将 `hdmi_refclk` 到该 TX 域的未知关系归因为未解析的参考源。原始工程仍触发 Strict CDC 阻断，建议 SDC 与路径明细逐项一致。CSI2Rx 的 OV13850 对照仍报告 346 条跨域与 124 条警告，时钟报告、路径和建议 SDC 一致。 [原始 SDC](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/a5gx_mistvga.sdc) · [CSI2Rx 输入记录](stage-macos-xci-block-memory-width.md)

器件上实际 TX 参考引脚、锁定与相位仍需在 Quartus 中核验。

Arria V RX 对照使用 `tools/ci/intel-rx-corpus.sh` 与固定提交 `2c777220ab53227404901dbd30660f15436917ef` 的 nEXO 原始接收封装验证。四条恢复时钟通道仍独立进入参考域，均保留待审查关系。 [原始接收封装](https://github.com/eraguzin-bnl/nEXO-WIB_Emulator/blob/2c777220ab53227404901dbd30660f15436917ef/GXB_RX.vhd)

按 `tools/ci/sv-corpus.sh` 和 `tools/ci/vhdl-corpus.sh` 列出的 109 个本地工程配置对照策略 177 与 178。唯一差异是 MiSTVGA TX 时钟的周期依据与时钟关系说明。全部配置的严格验收结论、CDC 路径及建议 SDC 一致，两版均有 2,830 条 `CDC-UNDRIVEN` 诊断。

## 本地验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。OpenCDC 0.96.1 的本机 Release 构建启用警告即错误。专项 CTest 通过 309 项，完整 CTest 通过 996 项。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/nativephy-master-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/nativephy-master-packages"
opencdc analyze MiSTVGA/fpga/a5gx/a5gx_mistvga.qpf --require-clean --quiet --json mistvga.json --suggest-sdc mistvga.sdc
opencdc analyze ov13850-netlist.ocdc.json --require-clean --quiet --json ov13850.json --suggest-sdc ov13850.sdc
```

DMG 与 TGZ 均通过 arm64 架构、签名与 SHA-256 校验。包内 GUI 在原生 Cocoa 模式下正确通过接通参考源的用例、阻断参考源固定的用例，并通过消息搜索、延迟列表和取消检查。包内 CLI 均通过完整 Strict CDC 回归。安装包使用本机 ad-hoc 签名。
