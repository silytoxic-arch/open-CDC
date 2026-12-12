# macOS Tcl 重读后的 I/O 延迟参考

以本地提交 `e834f6d` 和 Strict CDC 策略 248 为基线。`-add_delay` 可在同一个端口位和时序项上保留多个参考。若 Tcl 重读撤销其中一个参考，旧版按端口位汇总最终时序项，可能用剩余的参考时钟掩盖丢失的跨域检查。

策略 249 按最终解析的时钟、时钟源、参考边沿和参考引脚核对覆盖。`CON-TCL-DEFERRED-IO-DELAY` 以原声明和旧参考为单位，记录缺失的数据时序项和最多五个端口位。相同参考上的最终声明可覆盖原有时序项，适用于整个端口的假路径仍可覆盖其建立或保持检查。CDC 路径和建域继续使用最终有效的约束。

| 定向用例 | 验收 |
|---|---|
| 保留一个参考时钟，同时撤销另一个时钟的输入或输出延迟 | 标出撤销的参考和缺失时序项 |
| 同时约束同一参考时钟的两个边沿，撤销下降沿参考 | 继续使用上升沿参考，报告下降沿参考丢失 |
| 同时保留带引脚与直接使用时钟边沿的参考，撤销前者 | 标出原参考引脚 |
| 两个输出位共用参考时钟，只有一位保留相同参考 | 只报告失去原参考的端口位 |
| 最终同参考声明、整端口假路径及稳定 Tcl 条件 | 最终时序覆盖及正常跨域继续生效 |

Gowin 对照沿用 Sipeed 提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16` 与 [I/O 边界阶段](stage-macos-tcl-replay-io-boundaries.md) 的 Cam2DVI 网表、像素和串行时钟配置。附加脚本为 `data_p[0]` 和 `data_p[1]` 声明参考 `serial` 的最大延迟，并用 `-add_delay` 同时声明参考 `pixel` 的最大延迟。重读导致像素参考失效时，两位都仍有串行参考。补回 `data_p[1]` 的像素参考后，只报告 `data_p[0]` 的像素时序缺口。

| Cam2DVI 对照 | 策略 248 报告的缺口 | 策略 249 报告的缺口 | 两版保留的 `serial` 到 `pixel` 输出跨域端口 |
|---|---|---|---|
| 周期稳定 | 0 | 0 | `data_p[0]`、`data_p[1]` |
| 周期变化，撤销两位的像素参考 | 0 | `data_p[0]`、`data_p[1]` | 无 |
| 周期变化，最终只恢复第 1 位的像素参考 | 0 | `data_p[0]` | `data_p[1]` |

三个 Cam2DVI 对照均保留六条从 `pixel` 到 `serial` 的内部寄存器路径。

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[clock],[constraints]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向单元测试通过 160 个用例及 2,126 条断言。CLI 验收中新增八个定向用例，覆盖添加的输入与输出参考、同参考约束、不同参考边沿、参考引脚、部分恢复及整端口假路径。

另用 32 位输出验证同一 Tcl `foreach` 语句撤销物理时钟与虚拟时钟参考。策略 248 没有 I/O 缺口诊断，策略 249 分别报告两个参考各影响 32 位，并在每条诊断中列出五个位。

完整 CTest 通过 1,042 项，用时 36.19 秒。

只读挂载 DMG 后，包内 CLI、JSON、HTML 和 Cocoa 应用通过 25 个定向用例，含三组 Cam2DVI 对照。200 时钟报表、800 时钟关系矩阵和后台报表导出通过。应用与 CLI 均为 arm64，最低部署目标为 macOS 15.0。镜像、应用签名和 SHA-256 均通过校验。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及 Cam2DVI 整板网表。排除运行时间、启动时间和验收策略版本后，110 项的退出码、完整 JSON、诊断顺序及建议 SDC 均与基线一致。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `ecfc2a78650704ecce27ad9235edd75484413f226fe49f22c5e29654eb554223`。
