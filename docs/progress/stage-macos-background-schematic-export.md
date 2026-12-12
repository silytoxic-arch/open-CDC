# macOS 示意图后台导出

基线 `39eb97d` 在示意图工具栏点击 PNG 后，界面线程会完成编码和写入才返回。原生 Cocoa 回归在后台线程被占用时触发工具栏操作，基线仍立即生成了目标文件。

macOS 示意图工具栏现在与报告菜单共用后台导出流程。PNG 先在界面线程将当前场景绘制为有尺寸上限的图像，再交由后台编码和写入。SVG 将当前图形和只读分析结果交给后台生成和写入。导出期间可以切换路径，文件仍对应发起导出时的选中项。

后台任务在写入前检查目标与工程输入是否重叠。失败会在 Messages 显示 `REPORT-EXPORT`，并保留工程和目标输入。关闭请求会等待导出完成，成功后关闭窗口。导出失败时窗口保持打开。

## 回归验证

`gui.background_schematic_export` 从真实 smoke 工程触发 PNG 和 SVG 工具栏按钮。在后台线程被占用时检查文件尚未生成，切换路径后逐字节核对图像和矢量输出。用例同时检查指向当前工程清单的符号链接被拒绝，工程清单内容保持原样，并验证导出完成后才关闭窗口。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

10 项定向 CTest、980 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与上一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两份包内应用均通过 Apple Silicon 架构核对、ad hoc 签名验证和原生 Cocoa 导出回归。两个包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --background-schematic-export-test ../worktree/examples/smoke/smoke.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/background-schematic-export-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/background-schematic-export-packages"
```
