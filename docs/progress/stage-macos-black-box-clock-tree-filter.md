# macOS 时钟树聚焦黑盒跳过连接

**Clock Tree → Black-box skips only** 显示有黑盒跳过连接的时钟以及它们的上游时钟。时钟族列表按归属该族的去重跳过数量排序。画布与 SVG 使用同一分支范围，并显示该族的去重数量。在画布上按 Return 会打开所选时钟的跳过明细。

打开直接连接视图时，仍可查看该时钟的全部直接邻居。返回后恢复覆盖筛选。搜索未显示的时钟会打开它所在的完整时钟族。重跑后可继续查看当前筛选，最后一条记录移走时会显示空状态。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 构建启用编译警告即错误。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 5
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot "$preview"
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
```

- Cocoa 与 offscreen 的时钟图回归均通过。覆盖有跳过记录的多个族、同族采样边沿去重、仅保留上游链、Return 打开单时钟明细、直接连接往返、搜索展开完整族及重跑消除最后一条记录后的空状态。
- 核对原生截图及 Quick Look 渲染。示例只显示三张时钟卡片，摘要显示两条去重跳过连接，箭头和卡片标签完整可见。
- 全量 CTest 串行通过 1,101 项，用时 66.89 秒。测试前后均无 OpenCDC 进程。
