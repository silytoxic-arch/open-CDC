# macOS 反向 CDC 导航

基线为 `a94fbcc`。合成用例中，同一对时钟的正向与反向被分在两页，箭头菜单缺少跳转入口。Cam2DVI 也有两边均存在发现的实际时钟对。

在 **CDC Flows** 的箭头菜单选择 **Show reverse direction** 即可定位并高亮反向箭头。当前筛选隐藏反向时会临时显示该方向。若该方向在当前类别中没有发现，则显示有发现的类别。**Back to filtered flows** 恢复原筛选、页码和箭头。双击反向箭头可打开该方向的 CDC Paths。

## 验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot cam.png case-coverage-three/cam2dvi.ocdc.json
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app
```

合成用例覆盖跨页跳转、端点筛选、反向只存在另一类别的发现、单向箭头，以及重跑后临时范围失效时返回原箭头。Cam2DVI 通过菜单打开并导出了 `cmos_pclk_div2 → clk_x1`，Colorlight 验证了 `spiclk → sysclk`。默认 Cam2DVI 方向图和合成离线报告与基线逐字节一致。

完整 CTest 通过 1,093 项。原生 Cocoa 复测合成用例、混合时钟对、Cam2DVI 和 Colorlight。两项实际工程及合成用例的反向 SVG 与 offscreen 导出逐字节一致。本地应用通过 arm64 和签名校验。经 Launch Services 冷启动后，相隔四秒两次观察到同一主窗口。
