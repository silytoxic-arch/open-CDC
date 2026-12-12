# macOS 时钟树局部查看

基线为 `d2cc935`。选择时钟后点击 **Direct connections**，在 Clock Tree 内查看它的直接源和所有直接派生时钟。局部图和局部 SVG 共用排版。双击相邻时钟可继续浏览，并选择它的寄存器分组。**Review selected clock paths** 按当前时钟打开相应路径。

**Back to full family** 恢复时钟族的缩放和位置。重跑后，如果可唯一识别所选时钟，则继续显示局部图。局部图按宽度适配，窄窗和较高的图可以纵向滚动。**SVG…** 主按钮导出局部图，下拉菜单可导出整个时钟族。

## 验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot clocks.png
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app
```

定向测试覆盖直接上下游、相邻时钟跳转、跨族搜索、手动切换时钟族后退出局部图，以及按所选时钟打开 CDC 路径。回到时钟族和重跑后的回退均核对了缩放和滚动位置。Colorlight 窄窗预览同时显示 `sysclk`、直接源和 118 条待复核路径。合成例及 Colorlight 局部 SVG 与上一阶段逐字节一致，CLI 二进制亦通过对照。

完整 CTest 通过 1,093 项。封装版在原生 Cocoa 下复测时钟树、Colorlight 局部图和混合关系用例。其两个局部 SVG 与 offscreen 结果逐字节一致。应用通过 arm64 架构和本地临时签名校验，通过 Launch Services 冷启动后，相隔四秒两次观察到同一主窗口。
