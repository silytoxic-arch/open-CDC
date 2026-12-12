# macOS 时钟树复核刷新

基线为 `5763f25`。从时钟 A 的 **Direct connections** 打开待复核路径，然后重跑同一工程，原来的路径范围被清掉。混合用例复现了该行为。

重跑时根据时钟名称、来源和种类匹配时钟，根据新结果重建路径列表，按已有的受验证指纹恢复选中路径。时钟族复核按新时钟树计算成员。时钟匹配存在歧义、原时钟族已并入另一个族或当前类别没有剩余路径时，恢复之前的路径筛选。

## 验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json --screenshot mixed.png
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app
```

混合用例执行真实重跑，保留选中时钟的待复核范围、路径及示意图。合成用例覆盖时钟和路径编号变化、匹配歧义、派生时钟脱离原时钟族、原时钟族并入另一族。完整 CTest 通过 1,093 项。

封装应用以原生 Cocoa 复测混合用例、合成时钟树和 Colorlight 工程。混合和 Colorlight 的局部 SVG 及合成方向报告与基线逐字节一致。应用通过 arm64 架构和签名校验，经 Launch Services 冷启动后，相隔四秒两次观察到同一主窗口。
