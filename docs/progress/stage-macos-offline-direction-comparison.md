# macOS 离线双向 CDC 对比

基线为 `4745cb2`。应用内支持两条方向一起查看。原离线 HTML 的方向索引只能定位单条箭头，导出到不同页面的两个方向需要分别查看。

索引仅为报告中两个方向均存在的时钟对显示 **Compare**。浏览器从已导出的 SVG 中取出两条箭头，重排到同一张局部图，并保留原有的各方向计数和筛选。**Back to direction index** 或 Escape 返回发起对比的索引项。打印仍使用原报告页面。交互内容存放于同一个离线文件中。

## 验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot cam.png case-coverage-three/cam2dvi.ocdc.json
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app
```

合成报告包含 18 个方向和两页 SVG，只有一对方向显示对比按钮。Chrome 本地文件模式验证跨页拼图、只保留导出的违规计数、搜索和原箭头定位、键盘返回、窄视口与打印样式。Cam2DVI 对比图分别显示 137 条和 9 条待复核路径，浏览器验证期间没有外部请求。

完整 CTest 通过 1,093 项。封装版以原生 Cocoa 复测混合时钟对、合成用例、Cam2DVI 和 Colorlight。三份离线 HTML 与 offscreen 生成件逐字节一致，Cam2DVI 的独立对比 SVG 与基线逐字节一致。应用通过 arm64 和签名校验。经 Launch Services 冷启动后，相隔四秒两次观察到同一主窗口。
