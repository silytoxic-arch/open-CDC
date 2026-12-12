# macOS 分析期间退出

基线 `37ccfb8` 在分析仍排队等待执行时接受 Quit，窗口随即消失，后台分析需在应用销毁时取消和等待。

现在关闭请求会先通知分析任务取消。窗口保持可见并显示取消提示，后台的进度消息会暂缓更新该提示。分析停止后应用关闭窗口，本次结果不再发布。空闲窗口仍立即关闭。

## 复现与回归

Cocoa 自测用单线程池保留一个工作槽，让分析任务在退出动作触发时保持排队。测试依次触发菜单 Quit、再次关闭窗口及应用退出请求，并用随后运行的事件确认界面仍回应。释放工作槽后，核对分析取消、关闭最后一个窗口及应用事件循环退出。自测也覆盖空闲关闭。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。定向 Cocoa 退出自测与全部 947 项本机 CTest 均通过。软件版本为 0.96.1，Strict CDC 策略版本为 152。CLI 与此前通过 109 个真实工程配置对照的构建逐字节一致。

只读挂载 DMG，并完整解包 TGZ。两个包均通过 ARM64 架构、应用 ad hoc 签名和 SHA-256 校验。从两个包分别运行 Cocoa 应用，均通过退出与取消回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --close-analysis-test ../worktree/examples/smoke/smoke.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/close-running-analysis-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/close-running-analysis-packages"
```
