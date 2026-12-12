# macOS 离线 CDC 方向索引

基线为 `cfebf2a`。使用 **All matching directions as HTML with SVG** 导出报告后，可在 **Direction index** 按时钟名查找已导出的方向。每条结果附有该方向在当前筛选下的路径计数。选中时定位到所属页的实际箭头，并为该行显示高亮边框。索引和 SVG 均存放在同一离线文件中。

## 验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot clocks.png
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app
```

合成用例覆盖两页共 18 个方向，包含第二页的反向箭头及含 HTML 特殊字符的时钟名称。Chrome 在本地文件模式验证了名称筛选、无匹配提示、清空恢复和跨页定位。点击条目后，仅对应的 SVG 箭头行显示高亮。浏览器检查期间无外部资源请求。

完整 CTest 通过 1,093 项。封装版以原生 Cocoa 复测合成用例、Colorlight 板级工程和混合关系时钟对。Cocoa 和 offscreen 导出的合成 HTML 与局部时钟 SVG 分别逐字节一致。Colorlight 独立方向 SVG 与基线逐字节一致。应用通过 arm64 架构和本地临时签名校验，经 Launch Services 冷启动后，相隔四秒两次观察到同一进程的主窗口。
