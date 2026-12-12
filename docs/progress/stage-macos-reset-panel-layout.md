# macOS 恢复默认面板布局

基线 `eb877d5` 能跨进程恢复用户保存的自定义布局。将路径面板移到右侧并关闭、将工具栏移到底部后重启，View 菜单没有恢复默认布局的操作。

桌面端在载入已保存的布局前记录本次启动的默认面板安排。**View → Restore Default Panel Layout** 使用该记录恢复面板和工具栏。正常关闭窗口后，恢复后的布局会在下次启动时继续使用。

## 复现与回归

Cocoa 自测启动独立进程保存自定义布局，再启动进程恢复该布局并将 Report 面板浮动。触发恢复命令后检查路径面板重新显示并恢复分组、Report 面板重新停靠、工具栏回到默认区域，且窗口仍位于原位置并保持原尺寸。第三次启动核对重置布局已保存。损坏的设置继续使用默认布局。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。定向 Cocoa 自测与全部 949 项本机 CTest 均通过。应用版本为 0.96.1，Strict CDC 策略版本为 152。CLI 与通过 109 个真实工程配置对照的构建逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 ARM64 架构、应用 ad hoc 签名和 SHA-256 校验。两个包内的 Cocoa 应用均通过重置及重新启动后的布局回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa cmake "-DEXE=$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" \
    "-DWORK=$PWD/reset-panel-layout-candidate" -P ../worktree/tests/cli/RunWindowLayout.cmake
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/reset-panel-layout-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/reset-panel-layout-packages"
```
