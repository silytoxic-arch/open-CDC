# macOS Lattice LPF 总线路径例外

基线为本地提交 `7b1f0ab`。Lattice Diamond 用 `DEFINE BUS` 命名同一 LPF 文件内的一组网络，并允许 `BLOCK BUS` 引用这组网络。旧版将这两条语句列为忽略项。等效的普通 SDC 网络查询在部分成员缺失时仍会返回已匹配的成员，因此不能直接用于验证整组的完整性。 [Lattice Diamond 约束参考](https://manualzz.com/doc/o/nfpgm/lattice-3.4-help-diamond-help-constraints-reference-guide) · [Lattice 官方迁移示例](https://www.latticesemi.com/-/media/LatticeSemi/Documents/Help/Radiant32_Help.ashx?document_id=53584#page=162)

导入器收集文件内的多行定义，并把各成员放在同一组路径经过点中。声明可在文件内前向引用。成员按网络名或明确位下标解析。所有成员都能唯一定位时，才记录路径例外。重复定义、缺少终止分号和未定义总线触发 `CON-LPF-PARSE`。找不到或无法唯一定位的成员在 `BLOCK BUS` 原始行触发 `CON-LPF-BUS`，并提示复核建议 SDC。Strict CDC 策略为 257。

## 原工程与对照

ZX Spectrum 使用固定提交 `19f242c057e25b38254004b1ea57306a28d85414`、顶层 `spectrum`、ULX3S 默认配置 ECP5 85k 和 CABGA381，以及 Makefile 的 Verilog 文件列表与原始 `ulx3s_v20.lpf`。对照只修改本地约束副本。该提交的文件树中没有顶层许可证，组件版权以原文件标注为准。 [固定工程来源](https://github.com/lawrie/ulx3s_zx_spectrum/tree/19f242c057e25b38254004b1ea57306a28d85414)

| 对照 | 修复后 |
|---|---|
| 原版 LPF | 主时钟 40 ns，PLL 锁定信号到 USB 状态寄存器的路径报告潜在风险 |
| 在副本的第 459 行引用随后定义的总线，成员为 `dvi_clock_locked` 和 `cpuClockEnable` | 原路径记录第 459 行的例外，仍被评为潜在风险 |
| 用不存在的网络替换第二个成员 | 第 460 行报告缺失成员，整个总线例外跳过 |
| 两位向量的独立数据路径、直连及汇合旁路 | 只有经过总线成员的两条数据路径取得例外，四条 CDC 路径均保留 |
| 部分成员匹配、重复定义、未定义总线 | 严格检查阻止通过，报告和建议 SDC 保留复核提示 |

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
build/bin/opencdc_tests '[lpf],[diamond],[constraints],[sdc-suggest],[clock],[cdc]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 274 项及 5,005 条断言。

完整 CTest 通过 1,074 项，用时 34.33 秒。只读挂载 DMG 后，包内 CLI 复核 ULX3S 原工程、命名总线副本、两位路径、旁路及无效总线的 HTML 和建议 SDC。Cocoa 后台导出、200 时钟 JSON 和 800 时钟矩阵通过。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名及 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `a82543889e1c6492ac4ec35d12eb64f0669a4f0494762b6e9ee75690603c390a`。

使用 `analyze --quiet --require-clean --json … --suggest-sdc …` 完整对照 109 个固定 SystemVerilog/VHDL 工程配置和 Cam2DVI 整板。首次执行时系统临时目录空间不足。清理可重建的旧 CTest HTML 和 JSON 输出后，将前端临时文件和对照报告一起移到内存盘并重跑。基线在全部 110 项上复现了上阶段的退出码和路径数量。归一化启动时间、运行时间及策略版本 256 到 257 后，110 项的 JSON、诊断顺序、退出码和建议 SDC 均与基线一致。
