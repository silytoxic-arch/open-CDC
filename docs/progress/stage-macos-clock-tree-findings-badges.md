# macOS 时钟树结果标记

基线为 `220462a`。在混合结果用例中，时钟 A 有一条违规路径和一条待复核路径。原先的时钟卡片将两个数量连成同色文本。加入检查后，基线 GUI 用例报告卡片缺少独立的状态标记。

时钟卡片为违规和待复核分别显示红色和琥珀色标记。卡片只显示有发现的类别。完整时钟族与直接连接图的摘要继续分别显示两项总数，并将零计数显示为中性色。应用和独立 SVG 共用卡片标记的坐标与颜色。卡片提示包含完整计数。

## 验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json --screenshot mixed.png
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app
```

混合用例覆盖时钟 A 同时有一条违规路径和一条待复核路径。GUI 测试验证完整家族和直接连接视图的标记分别着色、互不重叠且位于卡片内。SVG 测试验证两种标记和摘要的颜色；Chrome 离线渲染进一步确认标签落在对应背景内。合成用例覆盖单类发现和零计数。全部 1,093 项 CTest 通过。

封装应用以原生 Cocoa 复测混合用例、合成时钟树和 Colorlight 板级工程，混合结果的完整和局部 SVG 与 offscreen 生成件逐字节一致。基线与本轮的合成 CDC Flows 离线报告和 Colorlight 方向 SVG 逐字节一致。本地应用通过 arm64 架构和签名校验，经 Launch Services 冷启动后，相隔四秒两次观察到同一进程的可见主窗口。
