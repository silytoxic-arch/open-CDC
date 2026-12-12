# macOS 定时输出覆盖审查

基线 `ac04c34` 在 `timed_output_unclocked` 工程中显示没有异步驱动的输出。该工程的 `top.raw → top.y` 依赖缺少源时钟域，输出的 setup 和 hold 检查未得到核验。分析已经记录这条覆盖缺口，基线 Output Ports 窗格没有显示它。

macOS 的 Output Ports 空列表说明当前报告没有列出定时输出跨域。存在缺少源时钟的连接时，窗格显示带连接数量的审查入口。点击后打开 Skipped Connections 并选中定时输出范围，列出原输出端点、参考时钟边沿、待核验检查和约束位置。输出跨域的豁免筛选不会隐藏该入口。

## 回归验证

- `timed_output_unclocked` 在没有跨域记录时显示覆盖入口，并可打开原 SDC 约束。
- `timed_output_mixed` 同时含一条跨域记录和一条缺少源时钟的连接。切换到没有匹配项的豁免筛选后仍可审查覆盖。
- `timed_output_partial_exception` 的 setup 例外只留下待核验的 hold 检查。
- `timed_output_constant` 复用同一窗口，验证换工程后清除先前覆盖提醒。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

定向 CTest 6 项、Cocoa 四个输出项目的连续自测及完整 CTest 957 项全部通过。CLI 与已对照 109 个真实工程配置的构建逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两种本机包均通过 arm64 架构、应用 ad hoc 签名及 SHA-256 校验。各包的 Cocoa 应用均通过上述四组输出项目的连续自测。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" \
    --output-coverage-test "$PWD/build/tests/strict_cdc_check"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/output-coverage-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/output-coverage-packages"
```
