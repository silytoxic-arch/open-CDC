# macOS 生成器周期核验

基线为 `a26ba5c`，Strict CDC 策略为 266。生成器输出约束与已核验的参考周期和硬件比值发生冲突时，报告保留原约束值及 `CON-PERIOD-MISMATCH`。受影响的周期无法用于 `get_property PERIOD`、依赖周期的 Tcl 条件和时序表达式。级联检查沿物理参考反向追溯，标注受影响的下游周期，并避免把上游冲突误报成独立的下游冲突。物理时钟身份和已经核验的同源关系仍可用于结构分析。 [AMD 生成时钟说明](https://docs.amd.com/r/2022.1-English/ug903-vivado-using-constraints/About-Generated-Clocks) · [ECP5 PLL 技术说明](https://www.latticesemi.com/api/document/download?id=50465#page=38)

Colorlight 沿用 GPL-3.0 的 `bbawj/fpga-web` 提交 `ed4bd598986f767e80843a0399f815a6d265e94e`，目标为 ECP5-25K、CABGA256、速度等级 7，顶层 `top`，配置为 `SYNTHESIS=1`、`DEBUG=1`、`TCP_ECHO_EN=0`。原 LPF 第 10 行将 `spiclk` 声明为 8 ns，模型基于参考周期和分频配置得出 19.2 ns。第 22 行 `flash_miso` 建立时间的周期派生部分现报告无法核验。已解析的寄存器时钟仍为 492/492，内部与输出跨域项分别为 118 条和 2 条，严格验收退出码为 5。第 68 行声明了 `phy0_rxc` 的周期，原工程仍缺少 RGMII 接收数据的输入时序。 [原始 LPF](https://github.com/bbawj/fpga-web/blob/ed4bd598986f767e80843a0399f815a6d265e94e/pinout.lpf) · [原始 PLL 配置](https://github.com/bbawj/fpga-web/blob/ed4bd598986f767e80843a0399f815a6d265e94e/rtl/clk_gen.sv#L44-L87)

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
opencdc analyze colorlight.ocdc.json --quiet --require-clean --json colorlight.json --html colorlight.html --suggest-sdc colorlight.sdc
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向用例覆盖有效周期、冲突周期、反向声明顺序的级联 PLL、自引用反馈周期、Tcl 条件中的时钟周期、LPF 计算时序与固定数值时序，以及保留原有同源路径判断。

完整 CTest 通过 1,090 项。只读挂载的 arm64 DMG 通过镜像校验和应用签名核验。包内 CLI 与 Cocoa 界面复测了有效与冲突周期，包内 CLI 核对了 Colorlight 的输入时序诊断，Cocoa 界面通过后台报告导出。安装包 SHA-256 为 `f468da158a1e81ac7cfaa8894a5d429bfbf589ebf2ab444722d41cca1f5dc0d5`。

最终 CLI 与基线对照了 110 个工程配置。归一化运行时间和策略版本后，109 份报告完全一致。Cam2DVI 的 11 个原有未知时钟关系更新了原因，并同步更新相应诊断。逐项比对确认全部 110 个配置的跨域结果、退出码及建议 SDC 一致。 [Cam2DVI 时钟配置阶段记录](stage-cam2dvi-dvi-clock-metadata.md)
