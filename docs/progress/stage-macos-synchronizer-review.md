# macOS 同步器结构审查

基线 `556ad52` 的原生 Cocoa 测试分析了 305 条独立的两级同步链。分析结果包含 305 个结构，桌面报告超过 300 个时只显示按类型统计，无法逐项打开。

Report 现在按每页最多 100 条显示同步器结构，保留结构 ID、类型、名称、时钟、判定和路径数。超过 300 条仍附带按类型的汇总。分页复用报告的导航方式，并独立于时钟对、未建模 RTL 和组合环路的页码。

点击路径数会打开 CDC Paths 并按分析结果中该结构的成员 ID 临时筛选。多路径握手和 FIFO 可以逐条审查。选择路径时，详情和示意图跟随。点击 **Back to filtered paths** 返回原筛选和选中项。重新分析或切换工程后，结构表从新结果的第一页显示。

## 回归验证

`gui.synchronizer_pages` 从现场生成的 Verilog 工程验证 305 个结构在四页中的链接、最后一页的路径和示意图跳转，以及无效页码、重新分析和旧结果的处理。HTML 导出逐个核对 305 个结构 ID。仓库的 `cdc_advanced` 工程另用于核对 FIFO 和握手的全部成员及恢复空筛选。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

10 项定向 CTest、981 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与上一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两份包内应用均通过 Apple Silicon 架构核对、ad hoc 签名验证和原生 Cocoa 同步器结构回归。两个包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --synchronizer-pages-test ../worktree/examples/cdc_advanced/cdc_advanced.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/synchronizer-review-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/synchronizer-review-packages"
```
