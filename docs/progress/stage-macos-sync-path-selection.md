# macOS 路径筛选与示意图同步

基线 `45f1c5e` 中，CDC 路径筛选到零条后，路径详情和示意图可能仍显示先前选择。Cocoa 自测在这种情况下成功导出了旧示意图。

筛选后保留仍可见的路径。原路径被隐藏时选择第一条可见结果，列表、详情及示意图同步更新。筛选到零条时清除路径详情与图形，PNG 和 SVG 导出要求重新选择路径。恢复可见路径后可以继续查看和导出示意图，图形生成仍使用同一次分析结果。

## 复现与回归

Cocoa 自测验证保留仍可见的选择、文本筛选和空的 Strict CDC 匹配条件、阻止生成旧 PNG 和 SVG、清除筛选后恢复选择与导出，以及没有匹配路径的实例范围。标准烟雾工程有 7 条路径，实例筛选工程有 23 条路径。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。定向 Cocoa 自测和全部 947 项本机 CTest 均通过。应用版本为 0.96.1，Strict CDC 策略版本为 152。CLI 与通过 109 个真实工程配置对照的构建逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 ARM64 架构、应用 ad hoc 签名和 SHA-256 校验。从两个包运行标准烟雾工程和实例筛选工程，均通过空筛选、路径恢复及图形导出检查。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --smoke-test ../worktree/examples/smoke/smoke.ocdc.json
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --smoke-test ../worktree/tests/reference/instance-filter/project.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/sync-path-selection-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/sync-path-selection-packages"
```
