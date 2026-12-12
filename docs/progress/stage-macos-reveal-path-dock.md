# macOS 隐藏路径面板后的导航

基线 `3293cc4` 中，关闭 CDC Paths 面板后，双击规则违规可以选择路径，但面板仍处于关闭状态，用户看不到结果。

从规则违规、Design Hierarchy 的实例路径命令或 Strict CDC 报告打开路径时，会显示 CDC Paths 面板并切换到该面板所在标签。导航继续选中目标路径或应用对应范围。自动分析仍尊重用户关闭面板的选择。

## 复现与回归

Cocoa 自测先关闭 CDC Paths 面板，再触发违规双击或实例导航，核对面板状态以及目标路径和筛选。Strict CDC 自测从关闭的面板触发报告链接，核对筛出的路径和可见面板。取消与重跑回归检查普通分析期间手动关闭的面板保持关闭。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。四项定向 Cocoa 自测与全部 948 项本机 CTest 均通过。应用版本为 0.96.1，Strict CDC 策略版本为 152。CLI 与通过 109 个真实工程配置对照的构建逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 ARM64 架构、应用 ad hoc 签名和 SHA-256 校验。从两个包运行烟雾工程和实例筛选工程，均通过关闭面板后的违规与实例导航回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --smoke-test ../worktree/examples/smoke/smoke.ocdc.json
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --smoke-test ../worktree/tests/reference/instance-filter/project.ocdc.json
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --acceptance-test build/tests/strict_cdc_check/crossing.ocdc.json
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --cancel-test ../worktree/examples/smoke/smoke.ocdc.json
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/reveal-path-dock-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/reveal-path-dock-packages"
```
