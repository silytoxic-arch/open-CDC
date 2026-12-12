# macOS 离线双向对比 SVG

基线为 `36b4179`。方向报告可以离线显示两条箭头，但对比区域没有单独保存为 SVG 的入口。

在离线报告的对比区选择 **Save SVG**，浏览器会生成独立的 `cdc-direction-comparison.svg`。文件包含当前两条箭头、各自计数、报告范围和导出时使用的筛选。过长的范围文字在图中显示摘要，完整文字保留于 SVG 说明中。生成过程在浏览器本地完成。

## 验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot cam.png case-coverage-three/cam2dvi.ocdc.json
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app
```

Chrome 从本地 HTML 实际下载了两份 SVG。合成报告只导出违规方向，下载文件保留违规类别、时钟搜索条件和两条箭头。Cam2DVI 的下载文件分别显示 137 条和 9 条待复核路径。两份文件均可按 SVG 解析，Cam2DVI 文件已独立打开核对布局。浏览器过程只使用本地文件和 Blob URL。

完整 CTest 通过 1,093 项。封装版以原生 Cocoa 复测混合时钟对、合成用例、Cam2DVI 和 Colorlight，三份离线 HTML 与 offscreen 生成件逐字节一致。Cam2DVI 的应用内对比 SVG 与基线逐字节一致。应用通过 arm64 架构和签名校验。通过 Launch Services 冷启动后，相隔四秒两次观察到同一主窗口。
