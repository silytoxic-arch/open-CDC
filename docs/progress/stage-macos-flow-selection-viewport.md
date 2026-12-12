# macOS CDC 方向选择后的视口

基线 `9b18715` 在单击 CDC Flows 页底的方向时会显示完整端点名区域。画布缩短后，选中的方向可能被裁切或滚出视口。合成回归用例复现了该问题。

鼠标和键盘选择现在都在端点名区域布局后显示完整高亮行。自动适配按两端卡片、方向箭头和高亮边框的范围计算，键盘翻页或缩短窗口后保留所选方向，窗口恢复高度后恢复常规比例。手动缩放和横向平移继续由用户控制。

## 本机验证

环境为 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3 和 Release 配置，启用编译警告即错误。

```sh
export LC_ALL=en_US.UTF-8
preview="$PWD/macos-flow-selection-viewport/preview"
mkdir -p "$preview"
cmake --build build --config Release --target opencdc-gui --parallel 3
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error -R '^gui\.(clock_(topology|pair_review|relation_sources)|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot "$preview/synthetic.png"
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot "$preview/cam2dvi.png" "$PWD/case-coverage-three/cam2dvi.ocdc.json"
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test "$PWD/build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json" --screenshot "$preview/mixed.png"
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
OPENCDC_MACOS_STAGING_ROOT="$workspace" cmake --build build --config Release --target opencdc-macos-app-checked
```

合成用例核对单击页底、缩短窗口、两向键盘翻页、恢复自动缩放以及保留手动缩放和平移。526 × 108 像素的局部预览包含两端卡片、箭头、高亮边框和端点名称。Cam2DVI 和混合判定工程的桌面用例通过，八份单方向、比较图、时钟上下文 SVG 与离线 HTML 样本与此前存档逐字节一致。

定向 CTest 串行通过 5 项，含 Strict CDC 夹具，耗时 25.83 秒。全量 CTest 串行通过 1,095 项，耗时 76.30 秒。签名应用只启动了一个实例，主窗口连续可见四秒后正常退出。发布包的可执行文件摘要已更新，并通过 arm64 架构和严格签名校验。验证结束后无 OpenCDC 进程，临时 RAM 卷已卸载。
