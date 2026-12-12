# Cam2DVI DVI TX 时钟配置

基线为 PR #16 的 `520b532cdcc88c758156121961e4e4b4dab4b27b`，版本 0.96.1，Strict CDC 策略版本 2。

## 原始输入与时钟来源

固定输入为 Sipeed TangMega-138KPro-example 的 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0。`cam2hdmi_alt/cam2dvi` 的原始 DVI TX 1.0 IPC 比已支持的 TLVDS、RGB888 配置多出 `USING_EXTERNAL_CLOCK=true` 和 `RX_CLOCK_IN_FREQUENCY=40`。未修改的 Verilog 封装将两个输入时钟转接给公开接口一致的 DVI TX。公开网表的四组 `OSER10` 均以 `I_rgb_clk` 接 `PCLK`，以 `I_serial_clk` 接 `FCLK`。板级 PLL 配置分别列出 74.25 MHz 和 371.25 MHz 的目标频率，用户指南要求串行时钟频率为像素时钟的五倍。[固定工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE) · [Gowin IPUG938](https://www.gowinsemi.com/upload/database_doc/2720/document/69cab0e35c660.pdf)

## 验证结果

- 基线拒绝 `RX_CLOCK_IN_FREQUENCY`，原始 DVI TX 独立工程无法完成分析。候选接受已核实的两个字段值，并要求公开封装与已有模型精确匹配。其他取值、缺少配对字段和改写后的封装在单元测试中分别验证。
- 两个固定用例对同一原始 DVI 源使用 13.468 ns 像素周期和 2.6936 ns 串行周期。两者均解析 7 个寄存器和 2 个时钟，HDL 诊断为 0 错误、0 警告。显式异步约束下 RGB、同步及使能各产生预期路径，共 6 条，Strict CDC 返回 3。通过像素时钟指定五倍派生关系后，报告 0 条跨域路径并返回 0。
- 原板 PLL 与原始 SDC 中两条相关时钟声明的独立组合解析 9 个寄存器。报告从 50 MHz 输入推导串行时钟为 370 MHz，同时发现像素时钟约束为 13.47 ns，与现有 PLL 模型推导的 13.51 ns 有差异。三时钟同源，CDC 路径为 0，`CON-PERIOD-MISMATCH` 仍使 Strict CDC 返回 5。该警告保留了原配置的板级验证缺口。
- 使用未替换的 `cam2dvi.gprj` 和原始 `TMDS_60HZ.sdc` 重跑，DVI TX 和 FIFO 均被模型识别。整板剩余 4 项错误，分别是视频帧缓冲与 DDR3 PHY 的受保护模块、两者封装中的 `GSR`。分析在前端停止。DVI TX 模型的范围为接口时钟与 CDC 依赖。
- macOS 15.3.1 arm64、Apple Clang 17.0.0 和 Qt 6.8.3。Debug CLI 720 项及 Release Qt 734 项 CTest 全部通过。

## 复现入口

```sh
ctest --test-dir build/macos-cli --output-on-failure --no-tests=error --parallel 4
ctest --test-dir build/macos-gui --output-on-failure --no-tests=error --parallel 5
bash tools/ci/sv-corpus.sh build/macos-gui/bin build/corpus-sv
build/macos-gui/bin/opencdc analyze build/corpus-sv/cam2dvi_tx-async.ocdc.json --require-clean
build/macos-gui/bin/opencdc analyze build/corpus-sv/cam2dvi_tx-derived.ocdc.json --require-clean
```
