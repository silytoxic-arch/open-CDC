# macOS Waivers 按需加载

基线 `f3b6084` 会在分析结果发布时为每条豁免创建九个 Qt 表格项。状态筛选逐行改变隐藏状态。50,000 条豁免会创建 450,000 个表格项。

Waivers 现直接读取分析结果，在视图请求时格式化选择条件、原因、使用次数、到期提示和来源。状态筛选保留原始次序和仍可见的选择。源码跳转、编辑和删除通过原始豁免记录定位。筛选结果为空、切换工程或进入只读状态时会更新操作按钮。

## Cocoa 测量

在同一台 Apple Silicon Mac 上，用 50,000 条包含四种状态的合成豁免各运行三次。面板初始化计时从分析数据已经构造后开始。峰值内存来自 `/usr/bin/time -l`，为整个自测进程的峰值，按十进制 MB 计算。表中为中位数。

| 指标 | 基线 | 按需加载 | 降幅 |
|---|---:|---:|---:|
| Waivers 初始化 | 168.6 ms | 11.6 ms | 93.1% |
| 进程峰值内存 | 288.3 MB | 89.8 MB | 68.8% |

## 回归验证

`gui.waiver_table` 核对状态筛选后保留选择、隐藏项无法选中、到期提示、源码行和编辑或删除请求的记录 ID。用例覆盖只读及空筛选状态。既有桌面用例仍通过实际工程验证增删改写入、重跑和取消。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

11 项定向 CTest、969 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与前一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个 Apple Silicon 包均通过应用 ad hoc 签名和 SHA-256 校验，包内原生 Cocoa 应用通过豁免表格、筛选及文件增删改回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa /usr/bin/time -l "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" --waiver-table-test 50000
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/waiver-table-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/waiver-table-packages"
```
