# macOS 时钟图视口

基线为 `f0271bf`。CDC Flows 默认按面板宽度同时呈现发起端、箭头和接收端。方向较多时可纵向滚动，也可点 **Fit all** 查看整页。大时钟树默认从根卡片左侧显示。

重跑同一工程时，当前方向匹配成功后保留手动缩放和拖动位置，按该方向在新页中的位置对齐。**Fit all** 的视图也会保留。SVG 使用分析结果的矢量坐标。

## 定向验证

- 合成用例覆盖 24 级时钟树的完整根卡片，以及窄面板中的 16 行方向图。检查整行横向可见、纵向可滚动和重跑后仍适配全页。
- 用 `endpoint_evidence_split_mixed` 在真实窗口的窄停靠面板验证 A → b 同时可见，放大并横向移动后通过 Analysis → Run 再次核对比例和位置。

## 本机构建

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

完整 CTest 通过 1,093 项。Colorlight 全工程方向 SVG 和 CLI 二进制与前一阶段逐字节一致。包内 Cocoa 复测窄面板中的两个端点、纵向滚动及重跑后的手动缩放和位置。

DMG 通过完整性、应用签名及 arm64 架构校验。新版通过 Launch Services 冷启动，并两次观察到同一进程的可见窗口。安装包 `OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `3b4df5b3d3531ca5c892db5a0472709a8cf79922543c0f61a200ba66d32d2f20`。
