# macOS 大量 CDC 路径的按方向复核

基线 `21ceff6` 在每次打开方向时扫描全部 CDC 路径。路径表接到选中 ID 后又逐行复核是否属于范围。现在方向图在首次分组时保存路径所属方向。路径表收到明确的路径范围后，只将这些行交给排序和显示，并继续显示工程路径总数。返回可恢复原筛选和路径选中项。

## 本机性能对照

使用 Apple Silicon、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.10.3 的 arm64 Release 构建。两版使用同一临时自测。合成结果含 20 万条发现，其中两条方向各含一条路径。先打开展示一个方向，再交替打开这两个方向 50 次，每次核对实际路径 ID。每版运行三轮，取三轮中位数的中位值。

| 操作 | 基线 | 修复后 |
| --- | ---: | ---: |
| 首次绘制方向图 | 7.65 ms | 8.41 ms |
| 已加载结果中切换小方向并显示路径 | 8.48 ms | 0.26 ms |

计时覆盖界面的同步处理。分析运行及重绘刷新未计时。首次绘制含分组和索引的建立。

8 项定向 CTest 通过。回归核对路径表只接收所选范围的底层行、重复 ID 的合并、工程总数、排序、重跑后的路径匹配，以及返回原筛选或失去原时钟对后的恢复。

最终构建的 1,094 项 CTest 串行通过，耗时 77.73 秒。签名应用冷启动后的主窗口持续可见四秒，唯一的桌面测试实例正常退出。发布包通过 arm64 架构和严格签名校验，检查结束时无 OpenCDC 进程。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 3
QT_QPA_PLATFORM=offscreen OPENCDC_MEASURE_FLOW_PATHS=1 build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app-checked
```
