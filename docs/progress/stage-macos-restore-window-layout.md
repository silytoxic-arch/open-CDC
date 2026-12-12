# macOS 窗口与面板布局恢复

基线 `bdfd6f0` 关闭桌面时不会记录用户调整过的布局。macOS 桌面现在把窗口位置、大小、面板停靠和显示状态及工具栏布局保存到应用的本机偏好设置。Cocoa 建立主窗口后恢复布局，再应用窗口位置和大小。无效的设置回退到默认布局。

保存发生在窗口接受关闭时。分析仍待取消时退出会延后，偏好设置会在分析停止、窗口实际关闭时写入。

## 复现与回归

Cocoa 自测通过两个独立进程保存并恢复窗口位置和大小、隐藏的路径面板及工具栏位置。第三个进程使用损坏的设置文件验证默认布局。运行中退出的自测核对等待期间没有写入布局，窗口接受关闭后才持久化。所有自测使用独立的临时设置。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。定向 Cocoa 自测与全部 949 项本机 CTest 均通过。无屏幕插件的虚拟显示宽度小于窗口最小宽度时，自测核对窗口与可用屏幕仍有重叠。应用版本为 0.96.1，Strict CDC 策略版本为 152。CLI 与通过 109 个真实工程配置对照的构建逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 ARM64 架构、应用 ad hoc 签名和 SHA-256 校验。两个包内的 Cocoa 应用均通过跨进程布局恢复、损坏设置及运行中退出回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa cmake "-DEXE=$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" \
    "-DWORK=$PWD/restore-window-layout-candidate" -P ../worktree/tests/cli/RunWindowLayout.cmake
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --close-analysis-test ../worktree/examples/smoke/smoke.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/restore-window-layout-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/restore-window-layout-packages"
```
