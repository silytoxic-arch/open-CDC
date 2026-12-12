# macOS 延迟表达式的周期回读

基线为本地提交 `e56e36d`。一个原本未解析的 `set_max_delay -datapath_only` 通过 Tcl 读取尚未声明周期的时钟 `b`。旧版建议为 `b` 导出 10 ns 占位周期。回读将延迟算式计算为 5 ns，随后把一条时钟关系未知的路径判为异步。使用同一周期的含时钟路径最大时延和最小时延也分别获得了 12 ns 和 10 ns。

导出器使用约束解析和时钟分析保存的证据检查最大、最小时延和 I/O 延迟算式。算式依赖的周期缺失时，可能填入该周期的建议时钟进入人工复核。检查沿生成主时钟和寄存器捕获时钟追溯，并保留 Tcl 算术和函数中的多个周期引用。导出器也核对已声明的最小或最大时延端点的时钟选择。无关候选和用户已设定的真实周期仍可照常使用。Strict CDC 策略沿用 249。

## 回读对照

| 用例 | 候选回读 |
|---|---|
| 时钟 `b` 周期待确认 | 两条最大时延和一条最小时延均保持未解析，独立输入 `c` 仍可建议 |
| Tcl `max` 引用两个未知周期 | 两个源时钟均进入复核 |
| 用户已将 `b` 声明为 14 ns | 两条最大时延分别为 7 ns 和 16 ns，最小时延为 14 ns |
| 生成时钟或寄存器 Q 上的已声明时钟 | 保留捕获侧的待确认时钟周期和未解析延迟 |
| 使用待确认周期的输入延迟 | 保留原有 CDC 覆盖提示 |
| 使用 `b[1]` 的已有最小及最大时延 | 保留原有时钟选择，独立的 `b[0]` 仍可导出 |

SURF GTP7 使用固定提交 `f0b5e3a7b5ab191be1cb5f4453e418299181c9d8`、顶层 `Pgp3Gtp7IpWrapper`、`xc7a200t` 速率等级 `-2` 和 6G 收发器 XCI。在单独的 SDC 副本中将 `stableClk` 留待确认，保留 `axil` 与 `txPll` 声明，并加入 `stableClk` 到 `axil` 的周期相关最大和最小时延。旧版回读将两项延迟计算为 5 ns 和 10 ns，并将 12 条关系未知的路径改判为异步。修复后两项延迟保持待解析，43 条 CDC 路径的分类保持 7 条异步及 36 条关系未知。恢复 6.4 ns 的 `stableClk` 声明后，最大和最小时延分别为 3.2 ns 和 6.4 ns，仍可导出独立的收发器时钟建议。 [SURF 固定工程配置](stage-macos-sdc-suggest-clock-periods.md) · [上游许可证](https://github.com/slaclab/surf/blob/f0b5e3a7b5ab191be1cb5f4453e418299181c9d8/LICENSE.txt)

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 190 个用例及 3,328 条断言。

完整 CTest 通过 1,060 项，用时 48.38 秒。只读挂载 DMG 后，包内 CLI、Cocoa、HTML 和 SDC 回读通过七组对照。200 时钟 JSON、800 时钟矩阵和桌面后台导出通过。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `871bbe971668a8e17cfcae6802c0c297f052070c59acb8ef9a12d71cc72cede7`。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置和 Cam2DVI 整板。排除启动与运行时间后，110 项的分析 JSON、诊断顺序、退出码和建议 SDC 均与基线一致。Cam2DVI 整板包含 243 条 CDC 路径。
