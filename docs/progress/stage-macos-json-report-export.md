# macOS 桌面 JSON 报告导出

基线 `0f6799c` 的桌面文件菜单提供 HTML、CSV 和建议约束导出。组合环路的完整 JSON 证据只能通过 CLI 取得。原生 Cocoa 夹具确认旧菜单缺少 JSON 导出入口。

macOS 的 `File → Export JSON Report` 将当前分析和 Strict CDC 判定交给现有后台报告任务。导出使用 CLI 的流式 JSON 编码器，包含已显示结果的时间、策略版本、判定和阻断项。组合环路切断列表包含全部记录。普通文件写完后原子发布。目标路径检查保护工程输入及其别名。

## 回归验证

扩展 `gui.background_export`，从 File 菜单打开保存对话框，并在后台写入前验证界面仍保留可浏览的结果。用例核对格式、分析时间、跨域条数、Strict CDC 判定、普通文件替换和工程清单别名保护。扩展 `gui.loop_cut_pages`，验证桌面 JSON 写出 503 条组合环路切断、末条源码位置以及完整阻断计数。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

9 项定向 CTest、978 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与上一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两份包内应用均通过 Apple Silicon 架构核对、ad hoc 签名验证和原生 Cocoa JSON 导出回归。两个包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --background-export-test ../worktree/examples/smoke/smoke.ocdc.json
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --loop-cut-pages-test
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/json-report-export-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/json-report-export-packages"
```
