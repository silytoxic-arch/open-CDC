# macOS 大工程诊断增量筛选

以 `99c20ea` 为基线。原 Messages 搜索在文字或严重级别变化时重新检查全部诊断。新版在确认新条件只会缩小匹配范围时复用当前匹配行，涵盖 ASCII 查询增加后缀、加入文本条件及收紧严重级别。退格、改词、放宽严重级别、更改已有的非 ASCII 查询及离开 Strict CDC 临时审查时重新筛选完整结果。仍用 Qt 原有的不区分大小写的查找规则匹配代码、正文、备注和文件路径。

`gui.message_model` 核对追加记录、前缀扩展、缩短后恢复顺序、用 ASCII 查询匹配 Unicode Kelvin 符号、严重级别变化及从 Strict CDC 临时筛选返回。`gui.message_search` 继续通过真实桌面操作检查 SDC 源码跳转、连续阻断项审查、切回原筛选和工程重跑。诊断仍能按原始源行查找。

## 大工程对照

沿用 [200 和 800 时钟工程](stage-macos-clock-json-relations.md)。在 Apple M4（`Mac16,10`、32 GiB、macOS 15.3.1）上使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 arm64 Release。两版使用同一原生 Cocoa 自测，各运行三次并交替顺序。

800 时钟用例从 `CLK_7` 依次扩展到 `CLK_79`、`CLK_799` 和一个无匹配的查询，再重新开始。每次应用累计测量三轮共九次扩展，计时覆盖搜索栏信号、Qt 模型重置和选中项恢复。每一步在计时之外执行一次完整 Qt 文本搜索，按源行逐项比对结果，并检查仍可见的诊断保持选中。加载、完整比对、每轮初始搜索和界面重绘在计时范围之外。

```sh
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --message-search-scale-test clocks-800/project.ocdc.json
```

| 工程 | 分析诊断 | 九次扩展总耗时的中位数，基线 → 新版 |
|---|---:|---:|
| 200 时钟 | 19,901 | 97.72 → 29.73 ms |
| 800 时钟 | 319,601 | 1,587.55 → 152.02 ms |

每轮的诊断顺序和选中状态均与完整 Qt 搜索相符。

## 本机回归与交付

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

完整 CTest 通过 1,008 项。DMG 完整性、应用签名和 SHA-256 校验通过。包内 CLI 和桌面主程序均为 arm64，最低部署目标为 macOS 15.0。

只读挂载后，包内 Cocoa 应用在 319,601 条诊断上通过逐行比对、选中项和查询恢复检查，也通过 Messages 模型、Strict CDC 阻断项审查和 SDC 源码导航自测。包内命令行和桌面还验证了严格模式的正常与违规用例，策略版本为 223。

DMG 的 SHA-256 为 `ed7fb9f6947cd6ea27cf8df342bee254688737bdf416a2ef1ce4ecfa07d1b9ea`。
