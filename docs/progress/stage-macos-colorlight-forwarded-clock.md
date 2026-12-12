# macOS Colorlight 转发时钟

基线为 `20b896a`，Strict CDC 策略为 264。Diamond LPF 的源同步 `CLOCK_TO_OUT` 通过 `CLKPORT` 或 `CLKNET` 指定发起侧时钟，通过 `CLKOUT PORT` 指定观测输出时钟的引脚。OpenCDC 分别核验两个参考位置，按实际输出边沿评估源时钟与接收时钟的 CDC 关系。MAX 与 MIN 继续对应建立与保持检查，偏移量相对输出时钟边沿表达。布线延迟及偏斜由 Diamond STA 核验。带 `OUTPUT_DELAY` 的转发形式和显式相位选项仍会在原始行提示复核。 [Diamond 约束参考](https://manualzz.com/doc/o/nfpgm/lattice-3.4-help-diamond-help-constraints-reference-guide)

ECP5 `ODDRX1F` 只有在两个数据相位为相反常量且复位已证实为无效时，才提供有确定极性的时钟转发。存在动态复位、输出为数据或找不到唯一参考边沿时，报告 `CON-LPF-CLKOUT`，该约束不参与输出域设置。建议 SDC 保留对应的人工核验提示。 [ECP5 高速 I/O 技术说明](https://www.latticesemi.com/-/media/LatticeSemi/Documents/ApplicationNotes/EH/FPGA-TN-02035-1-3-ECP5-ECP5-5G-HighSpeed-IO-Interface.ashx?document_id=50467#page=70)

整板沿用 GPL-3.0 的 `bbawj/fpga-web` 固定提交 `ed4bd598986f767e80843a0399f815a6d265e94e`，目标为 ECP5-25K、CABGA256、速度等级 7，顶层 `top`，配置为 `SYNTHESIS=1`、`DEBUG=1`、`TCP_ECHO_EN=0`。原版 `pinout.lpf` 第 83、84 行现在报告无法核实 `phy0_txc` 引脚的时钟边沿。RTL 的发起时钟接入 `sysclk`，转发 DDR 由动态 `mac_rst` 控制。第 185 行以 `sysclk90` 约束该引脚的独立声明也仍有跨域结果。492 个寄存器时钟均解析成功，120 条内部路径及 4 条输出跨域结果与基线一致，整板严格验收退出码为 5。 [原始 LPF](https://github.com/bbawj/fpga-web/blob/ed4bd598986f767e80843a0399f815a6d265e94e/pinout.lpf#L81-L84) · [转发 RTL](https://github.com/bbawj/fpga-web/blob/ed4bd598986f767e80843a0399f815a6d265e94e/rtl/rgmii_tx.sv#L48-L56) · [整板原语阶段记录](stage-macos-ecp5-board-primitives.md)

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
opencdc analyze colorlight.ocdc.json --quiet --require-clean --json colorlight.json --html colorlight.html --suggest-sdc colorlight.sdc
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

CLI 用例覆盖正相和反相、相同周期但独立的时钟、同域通过、动态复位、缺失发起侧时钟、错误引脚方向，以及总线两位的建立和保持检查。

完整 CTest 通过 1,088 项。只读挂载的 arm64 磁盘映像通过文件校验、应用签名与架构核验。包内 CLI 验证了转发时钟用例和 Colorlight 整板。Cocoa 应用通过同域验收、跨域与复位控制阻断、时钟矩阵和后台导出检查。整板 CDC 报告对照只归一化内置原语文件的临时目录前缀，保留文件名和行号。安装包 SHA-256 为 `32fa130a96b017bec1b5559db2cbd1439fe762be114a0b7f9d0fb13fcfd6a62a`。

最终 CLI 与基线对照了 110 个固定工程配置。归一化运行时间与策略版本后，报告内容、诊断顺序、退出码和建议 SDC 全部一致。
