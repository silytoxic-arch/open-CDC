# macOS 方向图结果标记

基线为 `f7d9dbb`。CDC Flows 将违规和待复核数量绘制为各自的带文字标签。同一方向有两类发现时，两项同时显示。违规为红色，待复核为琥珀色，仅待复核采用虚线箭头。布局沿用每页 16 个方向，窄面板可按宽度适配并纵向滚动。

应用、当前页 SVG 和分页 HTML 共用绘图，筛选作用于标签和箭头样式。每个 SVG 方向的标题保留两端全名和当前筛选下的计数。

## 本机构建与验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot clocks.png
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json --screenshot flows.png
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
qlmanage -t -s 980 -o . flows-mixed.svg
```

混合关系用例核对两个标签的颜色、间距，以及 SVG 中相同的标签文本和颜色。Quick Look 渲染的缩略图保留两个标签和完整箭头。分状态用例核对仅待复核方向的虚线和违规方向的实线。两个 SVG 页的离线报告包含 18 个违规方向，每个方向均显示红色标签。

Colorlight 板级工程的四个方向均保留原时钟端点、计数和待复核状态。该工程的时钟树 SVG 和 CLI 二进制与前一阶段逐字节一致。

完整 CTest 通过 1,093 项。包内 Cocoa 和 offscreen 生成的混合关系 SVG 和双页 HTML 逐字节一致。DMG 完整性、SHA-256、arm64 架构及应用本地临时签名均通过核对。通过 Launch Services 冷启动，两次相隔四秒观察到同一进程的主窗口。安装包的 SHA-256 为 `9f5e068ffe9f3c23cc169e0b0af9f1a7c8a813df1ca30ea313f9dba70a7f64c1`。
