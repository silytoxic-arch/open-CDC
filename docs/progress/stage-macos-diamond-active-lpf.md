# macOS Diamond 活动 LPF 的选择

基线为本地提交 `693a685`。Diamond 允许每个实现保存多份 LPF，当前实现只使用一份活动文件。公开的 FleaDSO 工程用 `excluded="TRUE"` 标记备用的 LPF。OpenCDC 原先会读取所有未排除的 LPF，重复时钟定义的结果由文件顺序决定。 [Lattice Diamond 3.14 帮助](https://www.latticesemi.com/-/media/LatticeSemi/Documents/Help/Diamond_3_14_Help.ashx?document_id=54428#page=43) · [固定的 FleaDSO 项目文件](https://github.com/PacktPublishing/Hands-On-Embedded-Programming-with-CPP-17/blob/039db667d8ac934536321619d2289a34680b383b/Chapter11/FleaDSO/FleaDSO.ldf)

导入器核对默认实现中的启用项。归一化后引用同一路径的重复条目只读取一次。多份不同 LPF 同时启用会在分析或导出前返回 `PRJ-LDF-LPF`，列出各候选文件。单份启用文件缺失时保留缺失诊断。Strict CDC 策略为 258。

## 原工程与对照

使用 f32c 固定提交 `546d817ee66a58dd282c44c8cc845b608b9b111c`，BSD-2-Clause，ULX3S 上的 ECP5 LFE5U-12F-8BG381C，默认实现 `impl1`，顶层 `top_sdram_dv`。原工程使用 `ulx3s_fer.lpf`。本地对照保留源码与原约束，另加一份把 `clk_25m` 声明为 12 ns 的 LPF。 [固定的 f32c 项目文件](https://github.com/f32c/f32c/blob/546d817ee66a58dd282c44c8cc845b608b9b111c/rtl/proj/lattice/ulx3s/sdram_dv/ulx3s_sdram_dv.ldf)

| 对照 | 基线 | 修复后 |
|---|---|---|
| 原工程及排除备用 LPF 的副本 | 主时钟 40 ns，15 条 CDC 路径 | 主时钟仍为 40 ns，15 条路径保留 |
| 同时启用原 LPF 和备用 LPF | 按文件顺序得到 12 ns 或 40 ns | 两种顺序均在分析前报错，列出两份文件 |
| 只启用备用 LPF | 主时钟 12 ns，原文件的跨时钟域例外未加载 | 延续显式选择，仅加载备用文件 |
| 同时列出同一 LPF 的两种路径写法 | 重复声明时钟 | 只读取一次，主时钟 40 ns，15 条路径保留 |
| 唯一启用的 LPF 缺失 | 缺失诊断，严格检查失败 | 缺失诊断和严格检查失败保留 |

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
build/bin/opencdc_tests '[diamond],[lpf],[constraints],[sdc-suggest],[clock],[cdc]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 275 项及 5,026 条断言。

完整 CTest 通过 1,075 项，最终一轮用时 29.79 秒。首次包内 Cocoa 验证在写入后台建议文件时失败。将包内验证的临时目录放入内存盘后，200 时钟 JSON、800 时钟矩阵、后台导出和输入保护均通过。

只读挂载 DMG 后，包内 CLI 复核原工程、显式启用与排除、重复路径、缺失文件和两种冲突顺序。导出的 OpenCDC 工程重新打开后仍使用唯一明确启用的 LPF。包内桌面应用通过了活动 LPF 工程的后台导出，并按预期拒绝打开冲突工程。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `6798ba0d3a3724c2a33953330e25ad54fd2e35c0026dd403bc3305046905cd79`。

使用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置和 Cam2DVI 整板。归一化启动时间、运行时间和策略版本 257 到 258 后，110 项的 JSON、诊断顺序、退出码及建议 SDC 均与基线一致。
