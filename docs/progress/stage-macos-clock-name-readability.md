# macOS 长时钟名辨识

基线为 `b6baf7b`。Cam2DVI 工程各条 DDR 数据通道的时钟名称包含很长的相同前缀和后缀。原有两行省略方式裁掉了 `data_lane_gen[0]` 至 `data_lane_gen[3]`，导致时钟树卡片和 CDC 方向图端点在图上显示相同的名称。

当两行标签相同时，优先显示可以区分时钟的层级片段，并在第二行显示末级名称。如果片段仍显示相同，则显示时钟编号。重名时钟使用搜索和复核视图已有的编号。提示、SVG 的文本说明和离线报告的方向索引继续保留完整名称。

## 验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot cam.png case-coverage-three/cam2dvi.ocdc.json
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app
```

合成用例验证重名编号、两个长名称的区别片段和 SVG 完整名称。Cam2DVI 工程的时钟树和 CDC 方向图均显示四条 DDR 通道各自的编号，前后对比的箭头数和完整名称一致。Colorlight 方向图和合成离线报告与基线逐字节一致。

完整 CTest 通过 1,093 项。封装版以原生 Cocoa 复测 Cam2DVI、Colorlight、混合状态及合成时钟图。Cam2DVI 的方向 SVG 与 offscreen 渲染逐字节一致。时钟树 SVG 去除临时原语目录前缀的差异后逐字节一致。应用通过 arm64 架构与签名校验。经 Launch Services 冷启动，相隔四秒两次观察到同一主窗口。
