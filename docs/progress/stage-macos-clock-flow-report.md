# macOS 全量方向图导出

基线为 `11d6a81`。在 CDC Flows 的 **SVG…** 下拉菜单选择 **All matching directions as HTML with SVG…**，即可把当前范围和筛选中的全部方向写入一份离线 HTML。每页保留最多 16 个方向和对应的 SVG，索引可跳到任一页。**SVG…** 主按钮继续导出当前页。

导出捕获启动时的时钟名称、范围、筛选和方向列表，在后台逐页写入。页面与应用共用排版，后台使用 Qt 的可重入文字布局和字体度量。文件使用报告路径保护和原子发布。 [Qt QTextLayout](https://doc.qt.io/qt-6.10/qtextlayout.html) · [Qt QFontMetricsF](https://doc.qt.io/qt-6.10/qfontmetricsf.html)

## 定向验证

- 18 个方向的合成例从图内第二页发起导出。核对两张 SVG 共 18 个方向，页范围、索引、前后页链接和筛选正确。捕获后修改搜索，报告仍使用捕获的范围。受保护的工程输入和空筛选分别拒绝导出。
- 在 `endpoint_evidence_split_mixed` 中按待复核状态导出，验证后台任务期间防止并发导出，以及路径和图形复核状态。

## 本机构建

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot clocks.png
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

完整 CTest 通过 1,093 项。包内 Cocoa 复测后台导出。包内与 offscreen 生成的两页 HTML 逐字节一致。Chrome 点击下一页链接后显示第二页的两个完整方向，页数和范围一致。Colorlight 的全工程单页 SVG 和 CLI 二进制与前一阶段逐字节一致。

DMG 通过完整性、应用签名和 arm64 架构校验。新版通过 Launch Services 冷启动，两次观察到同一进程的主窗口。安装包 `OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `3da95655f5a7a7ad81df8500fd165a0f1d909a9c68511e720ca9c53942e35bef`。
