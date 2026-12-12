# macOS 从 CDC 方向图打开时序依据

基线为 `b07b024`。在 CDC Flows 右键单个方向，选择 **Review clock relation**，可打开 Relations 中对应的发起端和接收端。箭头会高亮，复核后切回方向图可继续使用当前的筛选、缩放和位置。

同一个菜单提供 **Review CDC paths**，按当前状态筛选打开该方向的路径。无时钟的复位输入或端点未解析时，菜单提供路径复核。菜单打开期间若该方向被筛除，旧操作会失效。

## 验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot clocks.png
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json --screenshot review.png
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app
```

混合关系用例先将矩阵选到反向，再从箭头菜单打开 `A → b`，核对矩阵的正向单元格、既有路径筛选和图的缩放位置。合成用例覆盖无时钟复位、未解析端点、仅待复核的路径菜单、双击立即高亮，以及菜单打开期间筛掉箭头。Colorlight 的全工程方向 SVG、局部树 SVG 和 CLI 二进制与上一基线逐字节一致。

完整 CTest 通过 1,093 项。封装版以原生 Cocoa 复测时钟树、Colorlight 工程和混合关系时钟对。新版通过 arm64 架构和本地临时签名校验，经 Launch Services 冷启动后，相隔四秒两次观察到同一主窗口。
