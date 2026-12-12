# macOS 建议 SDC 的时钟周期回读

基线为本地提交 `84014de`。旧版对所有建议的基础时钟导出 `10.000`，包括分析器已经从 IP 配置或振荡器模型获取周期的时钟。如果先前的 Quartus SDC 将默认单位切换为皮秒，回读还会把占位值解释成 0.01 ns。

建议 SDC 使用时钟模型已验证的周期，并保留回读所需的数字精度。已知周期标为复核，波形仍需确认。未知周期保留 10 ns 占位和 `TODO` 提示。Quartus 建议在周期参数中显式写出 `ns`，既支持独立读取，也可追加到设有不同默认单位的 SDC 后。此操作保持原来的默认单位，后续的无单位声明按原单位解释。Strict CDC 策略沿用 249。[Quartus Timing Analyzer 周期语法](https://www.intel.com/programmable/technical-pdfs/683243.pdf#page=87)

## 回读对照

| 配置 | 原分析周期 | 基线回读 | 候选回读 |
|---|---:|---:|---:|
| SURF GTP7 接收时钟 | 2.56 ns | 10 ns | 2.56 ns |
| 同一工程的 `U_RX_PLL.CLKOUT2` | 5.12 ns | 20 ns | 5.12 ns |
| Gowin `OSC`，`GW1N-1`，分频值 7 | 29.166666666666668 ns | 10 ns | 29.166666666666668 ns |
| Quartus 原文件默认使用皮秒，外部 `b` 周期未提供 | 待填 | 0.01 ns | 10 ns，占位 |

SURF 沿用固定提交 `f0b5e3a7b5ab191be1cb5f4453e418299181c9d8`，器件为 `xc7a200t`、速率等级 `-2`，顶层为 `Pgp3Gtp7IpWrapper`，使用实际 6G 收发器 XCI。独立回读用例沿用 [时钟目标阶段](stage-macos-sdc-suggest-clock-targets.md) 的 SDC 副本，保留三条基础时钟声明。候选也保留 `U_RX_PLL.CLKOUT1` 的 2.56 ns 和 43 条寄存器跨域路径。含原分组的语料配置继续把可能改变分组的声明标记待复核。

Quartus 定向对照分别回读已知振荡器周期与待填写的外部时钟周期。两个用例追加的 `create_clock -name later -period 30000` 均仍解释为 30 ns。

Zynq `zynq_math_ip` 对照的 FCLK_CLK0 原周期为 20 ns。基线导出的 SDC 回读得到 10 ns，候选回读后仍为 20 ns，两次回读都通过 Strict CDC。

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 180 个用例及 2,766 条断言。完整 CTest 通过 1,050 项，用时 36.11 秒。

只读挂载 DMG 后，包内 CLI、HTML、Cocoa 和 SDC 回读通过五组用例。200 时钟 JSON 对照、800 时钟关系矩阵和桌面后台报表导出通过。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及原始 Cam2DVI 整板。排除运行和启动时间后，110 项的分析 JSON、诊断顺序及退出码均一致。100 项的建议 SDC 一致。逐行核对其余 10 项，确认 13 条声明改用已知周期和复核提示，目标选择器及分组均一致。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `3eaedcb5c2790712b41b195c88b7128b8c02443861f4b44661acf602e953e744`。
