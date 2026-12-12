# macOS 方向图两端筛选

基线为 `2f815a4`。在 CDC Flows 中开启 **By endpoint**，分别填写 **Launch clock** 和 **Capture clock**。两端均有条件时，方向要同时满足两项。留空其中一端可单独筛发起端或接收端。输入采用忽略大小写的时钟名片段匹配。

两种搜索方式各自保留输入。重跑同一工程保留当前搜索，打开工程时重置输入。方向图、当前页 SVG 和离线报告使用同一筛选结果。路径定位临时显示筛选范围外的方向时，可返回原来的两端条件。

## 本机构建与验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot clocks.png
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

合成用例核对双向跨域、互斥条件、仅接收端、切换模式、重跑、路径定位与返回，以及 SVG 过滤条件。混合关系用例核对窄窗、离线 HTML 和打开工程时的清理。

正反方向同时存在时，`DERIVED_1` 到 `ROOT` 只匹配一条违规路径。把接收端改为 `derived_17` 时结果为空。Colorlight 全工程方向 SVG 和 CLI 二进制与上一阶段逐字节一致。

完整 CTest 通过 1,093 项。包内原生 Cocoa 复测筛选、SVG 和后台 HTML 导出。其两端筛选 SVG 和双页 HTML 分别与 offscreen 结果逐字节一致。DMG 完整性、应用本地临时签名和 arm64 架构通过核对。通过 Launch Services 冷启动，两次相隔四秒观察到同一主窗口进程。安装包的 SHA-256 为 `b2122ff515cf5419aeb5ec94e5f84273152cb0f8686783439bc9bec6220f8af2`。
