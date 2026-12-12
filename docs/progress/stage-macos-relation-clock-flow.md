# macOS 从时钟关系矩阵打开 CDC 方向图

基线为 `62d0469`。Relations 的 **Show in CDC Flows** 按当前发起端和接收端定位箭头，汇总该方向的违规和待复核路径。筛选隐藏部分或全部发现时，图暂时显示该方向的全部发现。**Back to filtered flows** 恢复原有范围、搜索、状态和页码。切回 Relations 时可继续从原矩阵单元格复核。

该入口用于存在违规或待复核路径的方向。只有安全路径时，在 Relations 中用 **Show CDC paths** 查看对应路径。

## 验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-matrix-test 800
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json --screenshot review.png
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app
```

混合关系用例验证 `A → b` 的一条违规和一条待复核路径、反向空结果、既有筛选恢复及矩阵单元格保留。合成用例覆盖只有安全路径的时钟对，以及当前筛选已包含所有待复核路径的情况。800 时钟矩阵定向测试通过。Colorlight 全工程方向 SVG、局部树 SVG 和 CLI 二进制与上一基线逐字节一致。

完整 CTest 通过 1,093 项。封装版以原生 Cocoa 复测矩阵到方向图跳转及筛选恢复。应用通过 arm64 架构和本地临时签名校验，通过 Launch Services 冷启动后，相隔四秒两次观察到同一主窗口。
