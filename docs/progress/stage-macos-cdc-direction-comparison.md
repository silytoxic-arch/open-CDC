# macOS 双向 CDC 对比

基线为 `3e8038d`。已有箭头菜单可跳到反向，但示例中的两个方向位于不同页，需要来回翻页才能比较计数。

同一时钟对的两个方向都有发现时，可在箭头菜单使用 **Compare both directions**。对比图只包含这两个方向，分别显示各自的违规和待复核计数。当前状态筛选不限制对比图，退出后恢复原筛选、分页和选中箭头。双击任一箭头打开其路径，**SVG…** 将两条箭头导出到同一文件。重跑时若一侧没有剩余发现，恢复原筛选。

## 验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot cam.png case-coverage-three/cam2dvi.ocdc.json
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app
```

合成用例覆盖不同页的两个方向、当前筛选隐藏部分发现、各箭头的路径范围、对比 SVG，以及重跑后反向发现消失时恢复原图。Cam2DVI 的 `cmos_pclk_div2 → clk_x1` 有 137 条待复核路径，反向有 9 条。Colorlight 的 `spiclk → sysclk` 有 14 条待复核路径，反向有 15 条。两对实际工程都通过箭头菜单打开并导出了双向图。默认 Cam2DVI 方向 SVG 和合成全量离线报告与基线逐字节一致。

完整 CTest 通过 1,093 项。封装版以原生 Cocoa 复测混合时钟对、合成用例、Cam2DVI 和 Colorlight。三份对比 SVG 与 offscreen 生成件逐字节一致。应用通过 arm64 架构和签名校验，通过 Launch Services 冷启动后，相隔四秒两次观测到同一主窗口。
