# macOS Output Ports 按需加载

基线 `551bd59` 会为每条输出跨域创建八个 Qt 表格项，并逐行修改隐藏状态来应用豁免筛选。50,000 条记录会创建 400,000 个表格项。

Output Ports 直接读取分析结果里的原始记录。只有在视图请求单元格时才格式化端口、驱动、时钟、约束位置、指纹和豁免。筛选保留原始顺序和仍符合条件的选择。源码跳转、详情和豁免操作共用同一条分析记录。筛选结果为空时，详情和豁免按钮会同步更新。

## 原生 Cocoa 测量

在同一台 Apple Silicon Mac 上，用 50,000 条合成输出跨域各运行三次。视图初始化计时从分析数据已经构造后开始。峰值内存来自 `/usr/bin/time -l`，为整个自测进程的峰值，按十进制 MB 计算。表中为中位数。

| 指标 | 基线 | 按需加载 | 降幅 |
|---|---:|---:|---:|
| Output Ports 初始化 | 143.2 ms | 9.0 ms | 93.7% |
| 进程峰值内存 | 268.9 MB | 98.4 MB | 63.4% |

## 回归验证

`gui.output_table` 核对筛选后保留选择、原始约束行、豁免原因、指纹未验证时的操作限制、只读状态和空筛选结果。既有桌面测试通过实际工程核对输出覆盖说明、豁免写入及 Strict CDC 导航。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

16 项定向 CTest、968 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与前一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个 Apple Silicon 包均通过应用 ad hoc 签名和 SHA-256 校验，包内 Cocoa 应用通过输出记录、约束定位和豁免回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa /usr/bin/time -l "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" --output-table-test 50000
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/output-table-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/output-table-packages"
```
