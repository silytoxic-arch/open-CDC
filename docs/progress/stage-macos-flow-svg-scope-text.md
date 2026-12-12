# macOS CDC 方向 SVG 完整显示筛选范围

基线 `3112cfa` 的桌面 SVG 用省略号替代长时钟家族名和搜索条件。合成工程使用包含 DDR 通道编号和缓冲器名的长层级路径，复现了标题中部、搜索条件尾部的省略。

桌面 SVG 和离线报告页按图宽逐行排版标题、页计数和筛选文字，按行数预留图顶空间。离线报告下载的单方向与双向对比 SVG 复用导出时排版的完整范围文字。索引跳转、箭头、列头和计数仍以同一页的数据绘制。

## 本机验证

使用长家族名和同名搜索条件核对标题及元数据的可见 SVG 文本。用两页方向报告核对跨页对比、完整端点名，以及单方向和双向下载。

在 macOS 15.3.1 arm64 上使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.10.3 构建 Release。6 项定向 CTest 通过。本地 Chrome 打开离线报告并完成两种 SVG 下载，核对完整文字、换行后的边界和标题间距。短筛选及跨页对比的方向和计数也通过验证。

全量 CTest 串行通过 1,094 项，耗时 75.81 秒。签名应用冷启动后主窗口连续可见四秒，唯一的桌面测试实例随后正常退出。应用通过 arm64 架构和严格签名校验，检查结束时无 OpenCDC 进程。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 3
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot preview.png
cmake --build build --config Release --target opencdc-macos-app-checked
```
