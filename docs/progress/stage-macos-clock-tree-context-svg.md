# macOS 所选时钟局部 SVG

基线为 `847b35a`。在 Clock Tree 选择时钟后，**SVG…** 的下拉菜单提供 **Selected clock and direct connections as SVG…**。局部图分列显示直接源、所选时钟和所有直接派生时钟，保留时钟周期、寄存器数、CDC 路径数、待复核虚线和原始时序依据。按 **SVG…** 主按钮可导出整个时钟族。

局部图选用时钟树已确认可绘制的边，循环主时钟依赖沿用原图的待复核标记。保存对话框打开时若结果或所选时钟发生变化，会要求重新选择。导出沿用工程输入保护。

## 验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot clocks.png
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app
qlmanage -t -s 1000 -o . clocks-clock-context.svg
```

24 个时钟的派生链中，完整 SVG 宽 7,553.7 像素，局部 SVG 宽 916 像素。末端附近的局部图绘制三个相关卡片，以加粗边框标出所选时钟，并核对两个箭头的方向。用例还覆盖双子节点、被切断的循环、待复核虚线、选中时钟的计数、工程保护及禁用导出。

Colorlight 的 `sysclk` 局部图显示一个直接源、374 个寄存器和 118 条待复核路径。Quick Look 验证了合成链和 Colorlight 的局部图。包内 Cocoa 和 offscreen 的两个局部 SVG 均逐字节一致。CLI 和合成完整时钟树 SVG 分别通过与前一基线的逐字节对照。完整 CTest 通过 1,093 项。

独立应用通过 arm64 架构和本地临时签名校验。通过 Launch Services 冷启动，相隔四秒两次观察到同一主窗口。
