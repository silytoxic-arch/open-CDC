# macOS 分析结果来源与取消状态

基线 `3900cc5` 的 Cocoa 自测确认，取消请求发出后，工作线程停止前仍可再次触发 Cancel。同一工程重跑时，窗格可以浏览上一份分析结果，报告当时只显示原运行日期。

按下 Cancel 会立即显示取消状态并禁用该操作。已排队的进度事件会被忽略，直到工作线程完成退出。关闭窗口仍会先等待分析停止。

重跑时，状态栏标明正在查看先前结果，Report 显示该结果的 UTC 开始时间。取消后若保留结果，报告说明最近一次分析已取消，Strict CDC 状态标为上一次判定。首次分析取消时显示当前没有结果。完成一次新分析会替换这些提示和判定。

## 回归验证

使用 `examples/smoke` 和临时源码，测试首次取消、发布一个结果、再次取消、完成重试及源码丢失后的刷新。自测在取消请求后发出重复取消和进度事件，核对界面只接受一次请求并保持取消状态。核对保留结果的时间、Strict CDC 判定、提示及新结果发布后的恢复。定向用例还覆盖取消时关闭窗口以及豁免保存后的自动分析。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

8 项定向 CTest、Cocoa 的取消和 Strict CDC 自测，以及完整 961 项 CTest 均通过。CLI 与前一阶段的本地归档逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个 Apple Silicon 包均通过应用 ad hoc 签名及 SHA-256 校验，包内 Cocoa 应用通过取消和保留报告来源的回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" \
    --cancel-test "$PWD/../worktree/examples/smoke/smoke.ocdc.json"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/analysis-provenance-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/analysis-provenance-packages"
```
