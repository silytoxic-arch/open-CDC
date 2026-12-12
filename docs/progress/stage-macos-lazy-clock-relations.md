# macOS 时钟关系矩阵按需加载

基线 `d940607` 为每个时钟关系创建 Qt 表格条目，并为初始列宽扫描单元格。在 800 时钟的矩阵中，加载会一次创建 640,000 个条目。

macOS 关系矩阵现在通过 Qt 表模型读取现有分析结果。视图请求单元格时才获取关系、颜色或依据。初始列宽取自列标题和最宽的关系缩写，列仍可拖动调整。行表示发射时钟，列表示捕获时钟。切换工程时，旧索引失效。

## Cocoa 测量

在同一台 Apple Silicon Mac 上，用 800 个时钟的合成模型各运行三次。用例在数据已经构造后计时，覆盖 Clock Domains 视图的结果初始化。峰值内存来自 `/usr/bin/time -l`，按十进制 MB 计算，为整个自测进程的峰值。表内为中位数。

| 指标 | 基线 | 按需模型 | 降幅 |
|---|---:|---:|---:|
| 视图初始化 | 2,050.2 ms | 45.6 ms | 97.8% |
| 进程峰值内存 | 509.3 MB | 88.7 MB | 82.6% |

这些数据对应结果初始化阶段。分析引擎仍保存完整时钟关系，界面仍会统计有未知方向的时钟对。

## 回归验证

`gui.clock_matrix` 核对矩阵尺寸、行列标题、对角线、两个方向的关系颜色与解释、未知关系计数、列宽可调整及清空后的索引失效。基线使用同一自测复现了全量 Qt 条目分配。原生 Cocoa 自测还覆盖 800 时钟时位于矩阵边缘的关系。由 800 个单寄存器实例和 800 条时钟约束组成的合成 Verilog 工程通过全链路桌面自测。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

16 项定向 CTest 和 966 项完整 CTest 均通过。CLI 二进制与前一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个 Apple Silicon 包均通过应用 ad hoc 签名及 SHA-256 校验，包内原生 Cocoa 应用通过矩阵回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa /usr/bin/time -l "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" --clock-matrix-test 800
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/clock-matrix-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/clock-matrix-packages"
```
