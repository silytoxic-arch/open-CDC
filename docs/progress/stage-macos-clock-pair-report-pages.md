# macOS 时钟对报告分页

基线 `8852e3e` 将所有有向时钟对及各自的路径关系写进桌面报告的一张表。64 个时钟的合成工程生成 4,032 个分组。旧版在报告初始化时一次生成并加载全部表格行。

桌面报告每页最多显示 100 组，并保留既有顺序和各组的完整计数。分页链接在报告中显示。每组的路径数仍能打开准确的发射方向、捕获方向及路径关系。翻页保留报告的其他章节和已选跨域。新的分析结果从第一页显示。HTML 导出包含全部时钟对。

## Cocoa 测量

生成 64 个独立时钟，合成工程为每个有向组合实例化一条寄存器跨域。旧版和新版在同一台 Apple Silicon Mac 上各运行三次。就绪时间从后台分析开始计到结果界面发布。峰值内存来自 `/usr/bin/time -l`，按十进制 MB 计算。表内为中位数。

| 指标 | 基线 | 分页报告 | 降幅 |
|---|---:|---:|---:|
| 分析及报告就绪 | 340 ms | 182 ms | 46.5% |
| 进程峰值内存 | 190.7 MB | 150.3 MB | 21.2% |

## 回归验证

`gui.clock_pair_pages` 生成 18 个时钟和 306 条跨域。用例核对首页、第二页和最后一页的范围、最后一页的跨域跳转、无效页码、工程切换和完整 HTML 导出。既有 `gui.clock_pair_review` 继续覆盖少量记录及相同方向下的不同路径关系。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

8 项定向 CTest、970 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与前一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个 Apple Silicon 包均通过应用 ad hoc 签名和 SHA-256 校验。包内原生 Cocoa 应用通过报告翻页、路径导航和完整导出回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa /usr/bin/time -l "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" --clock-pair-pages-test 64
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/clock-pair-pages-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/clock-pair-pages-packages"
```
