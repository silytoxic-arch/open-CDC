# macOS CLI 多时钟安静模式

基线为 `2b481f0`。具有 800 个独立时钟的工程在 `--quiet` 下仍会输出逐对关系和每条未知关系诊断，标准输出约 139 MB。新版在安静模式用一行报告所有时钟对的总数，用另一行汇总具有 `CLK-RELATION-UNKNOWN` 信息诊断的时钟对。每个时钟的属性、阶段结果、其他诊断、报告路径和 Strict CDC 结论继续显示。默认模式及 JSON 和 HTML 报告保留逐对关系和原始诊断。Strict CDC 策略为 223。

`cli.quiet_clock_summary` 使用三个时钟和单向路径例外，核对双向关系、计数、原有告警及信息诊断、Strict CDC 退出 5，并对照默认和安静模式导出的 JSON 时钟、诊断、验收、统计及 CDC 段。另一用例核对前端失败时返回 1 并显示错误。

## 多时钟对照

沿用 [200 和 800 时钟生成方式](stage-macos-clock-json-relations.md)。在 Apple M4（`Mac16,10`、32 GiB、macOS 15.3.1）上以 Apple Clang 17.0.0、CMake 4.0.2、arm64 Release 构建。各规模交替运行两版各三次。测量命令启动至读取完标准输出的墙钟时间，并通过管道统计标准输出的字节和行数。

```sh
opencdc analyze clocks-800/project.ocdc.json --require-clean --quiet | wc -lc
opencdc analyze clocks-800/project.ocdc.json --require-clean --quiet --json result.json
```

首条命令的测试不带文件导出。表中为三次运行的中位数。

| 工程 | 时钟对 | 标准输出字节数，基线 → 新版 | 标准输出行数，基线 → 新版 | 耗时，基线 → 新版 |
|---|---:|---:|---:|---:|
| 200 时钟 | 19,900 | 8,562,229 → 17,310 | 40,027 → 228 | 35.33 → 24.19 ms |
| 800 时钟 | 319,600 | 138,881,630 → 63,513 | 640,027 → 828 | 438.17 → 249.44 ms |

800 时钟工程在两版仍以退出 5 提示未分析的异步输入。两份 JSON 排除运行时间字段后 SHA-256 相同，均含 319,600 对时钟关系及 319,601 条诊断。三个时钟的双向用例在默认模式下仅阶段耗时不同。

## 本机回归与交付

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

完整 CTest 通过 1,008 项。新测试在旧版上复现安静模式逐对输出的问题。DMG 镜像、应用签名和 SHA-256 校验通过，包内两个主程序均为 arm64，最低部署目标为 macOS 15.0。

只读挂载后，包内 CLI 对 800 时钟工程打印两处汇总并返回 5，导出的 JSON 排除运行时间字段后与基线一致。包内桌面通过严格模式的正常和违规用例以及后台报表导出测试。

DMG 的 SHA-256 为 `9179179f1c3ea55bf67a57fd1bf3da44827278f673600e6572a7dce026c8b0f1`。
