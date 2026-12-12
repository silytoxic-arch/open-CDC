# macOS 直接连接图的列标题

基线为 `1cfb97e`。在包含违规和待复核路径的用例中打开时钟 A 的 **Direct connections**，卡片可见，但初始视口裁切了上方的 **Selected clock** 标题。基线的 GUI 测试复现了裁切。

列标题固定在画布上方，重绘时按画布的横向坐标更新位置。垂直滚动较长的直接连接图仍可看见标题。打开和关闭局部图分别设置和移除标题栏，退出后恢复家族图的原有缩放和位置。独立 SVG 将标题保留在图内。

## 验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json --screenshot mixed.png
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app
```

混合用例复查单列标题完全可见。合成用例检查三列标题、退出后的家族视口恢复，以及包含 23 个直接派生时钟的窄窗口在垂直滚动、缩放和横移后的标题位置。Colorlight 工程复查两列标题与卡片对齐。

完整 CTest 通过 1,093 项。封装应用以原生 Cocoa 复测三个用例。混合和 Colorlight 的局部 SVG 以及合成方向报告均与基线逐字节一致。应用通过 arm64 架构和签名校验，经 Launch Services 冷启动后，相隔四秒两次观察到同一主窗口。
