# macOS 最大延时限制列表

基线 `4722a31` 在设置分析结果时，为每条最大延时限制创建六个 Qt 表格单元格。Cocoa 夹具提交 24,000 条结果，基线创建 144,000 个单元格对象。

macOS 表格从当前分析结果按需格式化单元格。窗口初始化列宽时最多采样 64 行，列仍可拖动调整。完整列表保留时钟或路径范围、起点和终点、字面量或 Tcl 表达式、解析数值或未解析状态，以及所属约束的位置。双击任意有位置的限制会打开该行对应的约束。重置结果时清空旧索引，无记录时隐藏该标签。

## 回归验证

`gui.max_delay_limits` 验证 257 条分析记录的首行及远端行、表头、工具提示、约束位置、无位置条目、空结果和重载。既有 Strict CDC 回归使用实际 SDC 夹具，核对限值与导出内容，并验证从主窗口跳转到真实约束文件。

## 原生 Cocoa 测量

在同一台 Apple Silicon Mac 各运行三次，计时范围为 Clock Domains 接收并发布含 24,000 条限制的合成结果。基线为 49.482、48.774、49.627 毫秒，按需读取后为 1.664、1.672、1.650 毫秒。中位数从 49.482 毫秒降至 1.664 毫秒，降幅约 97%。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

10 项定向 CTest、975 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与上一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两包内应用均通过 Apple Silicon 架构核对、ad hoc 签名验证和原生 Cocoa 最大延时表回归。两个包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --max-delay-limits-test 24000
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/max-delay-table-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/max-delay-table-packages"
```
