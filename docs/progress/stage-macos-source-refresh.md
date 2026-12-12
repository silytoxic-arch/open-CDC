# macOS 分析完成后的源码窗格刷新

基线 `c39e100` 打开源码并高亮其中一行。外部编辑器原子替换源码并插入一行后，新分析完成，但窗格继续显示初始文本和旧行高亮。

桌面端发布新分析结果时，使用分析器的源码解码器重新读取当前窗格中的文件。文件内容一致时保留现有文档与高亮。内容变化时恢复新文档范围内的滚动位置，清除旧高亮，再由新诊断或手动导航选定对应行。文件已删除时显示打开失败，恢复后可以再次定位。取消普通重跑时，上次已发布的结果和源码窗格仍可查看。

## 复现与回归

Cocoa 取消自测使用临时 HDL 文件，验证首次分析保留高亮、原子替换后取消的分析保留旧视图、完整重跑后刷新显示并定位新行，以及文件删除和恢复后的导航。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。定向 Cocoa 自测和全部 945 项本机 CTest 均通过。软件版本为 0.96.1，Strict CDC 策略版本为 152。构建的 CLI 与此前通过 109 个真实工程配置对照的 CLI 逐字节一致。

只读挂载 DMG，并完整解包 TGZ。两个包的 ARM64 架构、应用 ad hoc 签名和 SHA-256 校验均通过。从两个包启动 Cocoa 应用，均通过源码替换、取消、重跑及源文件缺失恢复回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --cancel-test ../worktree/examples/smoke/smoke.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/source-refresh-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/source-refresh-packages"
```
