# macOS Lattice LPF 时钟和路径约束的语句边界

基线为本地提交 `c105778`。LPF 结尾缺少分号的时钟声明曾被当作完整偏好，可能覆盖已有周期。重复的 `FROM` 或 `TO` 则只留下最后一个端点。此次验证也发现，数值与单位紧邻的时钟声明和末尾带斜杠的单元名无法按现有导入流程解析。Lattice 文档给出了紧邻单位及末尾斜杠的写法，并说明时钟块约束的方向。 [Lattice 约束示例](https://www.latticesemi.com/api/document/download?id=52261#page=19) · [Lattice 时钟路径方向说明](https://www.latticesemi.com/support/answerdatabase/1/9/6/1964)

导入器核对分号、目标引号、时钟单位和路径端点，保留原始出错行。若能识别下一条独立偏好，则继续导入。完整的 `FREQUENCY` 和 `PERIOD` 支持紧邻单位以及既有的 `PAR_ADJ` 与 `HOLD_MARGIN` 参数。导入会识别 Diamond 单元名的尾部斜杠。无效的时钟或路径偏好提示人工核验，依赖它们的生成时钟和分组建议暂缓导出。Strict CDC 策略为 255。

## 原工程与对照

ZX Spectrum 使用固定提交 `19f242c057e25b38254004b1ea57306a28d85414`、顶层 `spectrum`、ULX3S 默认配置 ECP5 85k 和 CABGA381，以及 Makefile 的原始 Verilog 文件列表与 `ulx3s_v20.lpf`。复现只修改本地 LPF 副本。该提交的文件树中没有顶层许可证，组件版权以原文件标注为准。 [固定工程来源](https://github.com/lawrie/ulx3s_zx_spectrum/tree/19f242c057e25b38254004b1ea57306a28d85414)

| 对照 | 基线 | 修复后 |
|---|---|---|
| ZX Spectrum 原版 LPF | 主时钟 40 ns | 主时钟仍为 40 ns |
| 末尾加一条缺少分号的 3 MHz 声明 | 覆盖主时钟为约 333.33 ns | 保留 40 ns，并在副本的实际行报告缺少分号 |
| 将原来的 `25 MHZ` 写成 `25MHZ` | 无法核验主时钟周期 | 导入 40 ns，原始 CDC 路径保留 |
| `BLOCK PATH` 重复 `FROM` | 将最后一个来源错误应用为路径例外 | 拒绝该偏好，两条跨域关系均保留为未知 |
| `BLOCK PATH` 的单元目标为 `qb_reg/` | 目标未匹配 | 仅所选路径取得异步关系 |
| 缺少分号的偏好后跟独立的完整频率声明 | 应用了前一条的错误周期 | 保留前一个已验证周期，并应用后一条完整声明 |

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
build/bin/opencdc_tests '[lpf],[diamond],[constraints],[sdc-suggest],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 204 个用例及 3,969 条断言。

完整 CTest 通过 1,071 项，用时 32.86 秒。只读挂载 DMG 后，包内 CLI 通过 ULX3S 和三组最小 LPF 对照的周期、源码行号、方向性例外、HTML 和建议 SDC 检查。Cocoa 后台导出、200 时钟 JSON 和 800 时钟矩阵通过。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `16a1ef99684106f009933d6b53458cd1ecd4fbe46d3b12402a873e363a2667bd`。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置和 Cam2DVI 整板。归一化启动与运行时间及策略版本 254 到 255 后，110 项的 JSON、诊断顺序、退出码及建议 SDC 均与基线一致。ZX Spectrum 保留一条跨域路径，Liron 保留 17 条，Cam2DVI 整板保留 243 条。
