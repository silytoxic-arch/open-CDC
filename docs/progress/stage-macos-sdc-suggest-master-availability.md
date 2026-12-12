# macOS 分频建议的主时钟可用性

基线为本地提交 `ae44047`。输入时钟的候选名称可能改变已有互斥分组，GTX 恢复时钟也可能缺少可移植的唯一引脚。这两种情况均会暂缓主时钟声明。旧版在这些情况下输出的下游 `create_generated_clock` 回读后缺少可验证的周期。输入经过 BUFR 等模型中的自动派生时钟时也可复现。

导出器沿主时钟依赖顺序确认可用性。主时钟声明暂缓后，依赖该时钟的分频建议转为 `VERIFY` 注释。这个检查沿级联分频器和厂商自动派生时钟传递。已经成功导出的基础时钟可作为分频比的参考，周期未知时仍带 `TODO`。Strict CDC 策略沿用 249。

## 回读对照

| 主时钟来源 | 主时钟暂缓时 | 主时钟可导出时 |
|---|---|---|
| 输入总线 `a[1]` | 原有分组选择器保留，两个下游分频进入复核 | 从 10 ns 占位周期回读两级分频为 40 ns |
| 输入经 BUFR 二分频 | BUFR 和两个后续分频的依赖逐级显示 | 从 10 ns 占位周期回读末级分频为 80 ns |
| GTXE2_CHANNEL 恢复时钟 | 转义实例路径无法用唯一引脚表达，下游分频进入复核 | 可定位的 `RXOUTCLK` 从 10 ns 占位周期回读分频为 20 ns |

三个暂缓场景的建议 SDC 只含注释。回读逐项比对时钟模型、分析诊断、CDC 路径和 Strict CDC 结果。三个可导出场景核对主时钟的声明顺序、`TODO` 周期提示、回读周期和 CDC 端点。表中周期用于验证回读倍数，实际输入周期由项目提供。

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 183 个用例及 3,046 条断言。

完整 CTest 通过 1,053 项，用时 36.09 秒。只读挂载 DMG 后，包内 CLI 和 Cocoa 应用通过六组主时钟对照。包内 CLI 的 HTML 建议、SDC 回读、200 时钟 JSON 对照，以及桌面 800 时钟矩阵和后台导出均通过。CLI 和桌面应用的最低部署目标为 macOS 15.0，镜像完整性、应用签名和 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `1f20729b60334a4eb29f6455fca1e6bdba2bf85305a24224d993a118ec57b6c1`。

## 固定工程对照

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置和 Cam2DVI 整板。排除启动与运行时间后，110 项的分析 JSON、诊断顺序和退出码一致。可执行 SDC 的内容和顺序均一致。18 项把基础时钟声明移到相关厂商派生时钟注释之前，另有 7 项更新了上游审查提示。

使用 SURF 固定提交 `f0b5e3a7b5ab191be1cb5f4453e418299181c9d8` 的 GTP7、GTX7 和 GTH 工程验证实际的收发器依赖。GTP7 配置的接收时钟声明因现有分组进入复核，两个依赖它的 PLL 输出现在都附带上游审查提示。分别回读两版建议 SDC，`Pgp3Gtp7IpWrapper` 的 43 条 CDC 路径、`U_RX_PLL.CLKOUT1` 的 2.56 ns 和 `U_RX_PLL.CLKOUT2` 的 5.12 ns 均一致。 [GTP7 配置与周期证据](stage-macos-sdc-suggest-clock-periods.md)
