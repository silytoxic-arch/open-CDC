# macOS CDC 所选方向 SVG

基线为 `589f788`。通过 CDC 路径或关系矩阵定位到第二页反向箭头后，图中有高亮，整页 SVG 中没有。加入针对该行的断言后，基线的 GUI 测试复现了这个差异。

当前页 SVG 按导出时的选中状态绘制高亮。通过 **Selected direction as SVG** 或箭头菜单的 **Export this direction as SVG** 可导出单个方向，其中的违规和待复核路径数沿用当前状态筛选。离线全量报告仍由点击方向索引决定高亮。切换图形或筛选后，界面重新判断是否还有可导出的选中方向。

## 验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot clocks.png
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app
```

GUI 用例验证第二页选中箭头、双击后更换选中行、无选中方向和受保护项目路径，以及单方向导出保留临时查看的待复核筛选。Chrome 以本地文件模式渲染了整页和单方向 SVG，确认蓝色边框只标中指定的反向箭头。合成用例的全量离线 HTML 及 Colorlight 工程的未选中方向 SVG 与基线逐字节一致。

全部 1,093 项 CTest 通过。包内原生 Cocoa 复测合成时钟方向、Colorlight 板级工程和混合关系时钟对。两份带高亮的 SVG 和全量 HTML 在 Cocoa 和 offscreen 下逐字节一致。本地应用通过 arm64 和签名校验，经 Launch Services 冷启动后，相隔四秒两次观察到同一进程的可见主窗口。
