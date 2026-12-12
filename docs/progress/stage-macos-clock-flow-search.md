# macOS CDC 方向筛选

基线为 `7b47a8c`。**CDC Flows** 可以查看当前时钟族或整个工程。全工程范围按发起、接收端点和无时钟发起的状态汇总方向，对每条路径计一次。搜索匹配发起或接收时钟的显示名称，大小写不敏感。

**Violations only** 和 **Review only** 影响汇总计数、方向列表、双击打开的路径以及当前页 SVG。按待复核筛选时，以待复核路径数排序。切换范围或筛选回到第一页。无匹配时导出按钮不可用。SVG 写入当前范围、筛选条件和分页位置。

## 定向验证

- 合成结果核对跨族路径在全工程中只计一次，并用大小写及前后空格不同的时钟名搜索其他时钟族。覆盖从末页筛选、空结果、隐藏方向的旧点击及 SVG 筛选说明。
- 用 `endpoint_evidence_split_mixed` 核对 A → b 在两个状态筛选中各显示一条对应路径，并复测返回前一筛选。
- Colorlight 全工程 SVG 的四个方向共 118 条待复核路径，逐方向与 CLI JSON 核对。当前时钟族的 SVG 与上一阶段逐字节一致。

## 本机构建

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot clocks.png
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json
qlmanage -t -s 1000 -o preview clocks-flows-project.svg
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

完整 CTest 通过 1,093 项，CLI 二进制与前一阶段逐字节一致。安装包内的 Cocoa 版复测工程级搜索、按状态打开路径及恢复筛选。合成工程的全工程 SVG 在打包前后逐字节一致。Colorlight 的全工程图在 Quick Look 中显示全部四个方向。

DMG 通过完整性、应用签名和 arm64 架构校验。本地应用通过 Launch Services 冷启动，并两次观察到同一进程的可见窗口。安装包 `OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `16a30ba622cab5fac9f5a34f345f7f640b1ab681073956698b865dad12f48c8e`。
