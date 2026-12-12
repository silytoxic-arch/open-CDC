# macOS 时钟域方向图

基线为 `128f64c`。**Clock Domains → Clock Tree** 的图形选择器新增 **CDC Flows**。每行展示发起时钟、指向接收时钟的箭头和路径结果。方向按违规数和待复核数排序，每页最多 16 行。当前时钟族的端点用浅蓝背景显示，跨族伙伴也显示完整方向。无时钟发起的异步复位标记为 **Unclocked reset input**。

同一对端点的正向和反向各显示一行。双击一行打开该方向的违规和待复核路径及原理图。**Back to filtered paths** 恢复之前的筛选。**SVG…** 导出当前页并记录其在整族中的方向范围。

## 定向验证

- 合成时钟族覆盖跨族方向、不带发起时钟的复位、空结果及 SVG 箭头。18 个方向的用例覆盖分页、反向路径、同方向不同状态和安全路径排除。
- 用 `endpoint_evidence_split_mixed` 核对 A → b 的违规、待复核路径及返回前一筛选。
- Colorlight 的 118 条待复核路径分成四个方向。与 CLI JSON 核对，`sysclk` → `phy0_rxc` 为 73 条，反向为 16 条，`sysclk` → `spiclk` 为 15 条，反向为 14 条。

## 本机构建

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot clocks.png
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json
qlmanage -t -s 1000 -o preview clocks-flows.svg
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

完整 CTest 通过 1,093 项。CLI 二进制与上一阶段逐字节一致。Cocoa 版复测合成正反向及实际工程的路径跳转和筛选恢复。示例方向 SVG 在打包与非打包版本之间逐字节一致。Colorlight 的方向 SVG 也在包内复核，并用 Quick Look 检查了末行箭头与两个端点。

DMG 通过完整性、应用签名和 arm64 架构校验。本地安装的应用通过 Launch Services 冷启动，两次观察到同一进程的可见窗口。安装包 `OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `1a8b87b0cb3b5f5f88df195ffcec83d698e8ab5f3b964e8870081cee900b9f16`。
