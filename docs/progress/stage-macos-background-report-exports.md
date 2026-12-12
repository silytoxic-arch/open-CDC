# macOS 后台报告导出

基线 `ea55e31` 在文件菜单处理函数中同步校验目标路径、生成报告并写入文件。原生 Cocoa 回归占用工作线程后发起导出，基线仍在调用返回前写出 HTML，暴露了界面线程等待导出的问题。

文件菜单的 HTML、四份 CSV 和建议 SDC 由后台线程生成和写入。导出使用启动时的分析结果、Strict CDC 判定和工程路径。用户仍可浏览当前结果。分析、工程切换、豁免修改及其他导出须等当前任务结束。

后台写入沿用现有输入路径检查、原子写入及 CSV 批量发布机制。关闭窗口时先等待导出。写入成功后关闭窗口，失败时保留窗口和分析结果，并在 Messages 显示 `REPORT-EXPORT` 诊断。

## 回归验证

`gui.background_export` 占用工作线程后提交 HTML，确认界面事件在文件生成前得到处理。用例同时验证导出期间保留结果、阻止新的导出和工程切换、保护当前工程清单、失败后保留窗口、生成建议 SDC，以及关闭前写完四份 CSV。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

12 项定向 CTest、971 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与上一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个 Apple Silicon 包均通过 ad hoc 签名和 SHA-256 校验。两份包内应用均通过后台报告导出原生 Cocoa 回归。本阶段仅在 Apple Silicon 上构建和验证。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --background-export-test ../worktree/examples/smoke/smoke.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/background-export-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/background-export-packages"
```
