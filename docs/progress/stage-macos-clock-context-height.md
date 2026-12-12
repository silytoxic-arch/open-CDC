# macOS 直接连接图的卡片高度适配

基线 `1db904f` 的混合判定预览中，窄面板的选中时钟卡片比画布视口高，底部边框和 CDC 标记被裁切。混合时钟对和合成时钟树回归都复现了该问题。

直接连接图自动适配时使用所选卡片含边框的实际高度，并以标题栏下方的视口为准留出显示余量。视口变矮时降低自动缩放，恢复高度时返回常规比例。较长的图继续支持纵向滚动，手动缩放保持用户设定的比例。

## 本机验证

环境为 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3 和 Release 配置，启用编译警告即错误。

```sh
export LC_ALL=en_US.UTF-8
preview="$PWD/macos-clock-context-height/preview"
mkdir -p "$preview"
cmake --build build --config Release --target opencdc-gui --parallel 3
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error -R '^gui\.(clock_(topology|pair_review|relation_sources)|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test "$PWD/build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json" --screenshot "$preview/mixed.png"
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot "$preview/cam2dvi.png" "$PWD/case-coverage-three/cam2dvi.ocdc.json"
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
OPENCDC_MACOS_STAGING_ROOT="$workspace" cmake --build build --config Release --target opencdc-macos-app-checked
```

混合用例的 500 × 274 像素短面板预览完整显示了选中卡片、边框以及违规和待复核标记。合成用例缩短并恢复了含 23 个直接派生时钟的视图，核对了卡片、纵向滚动、自动缩放恢复和手动缩放。Cam2DVI 窄窗口预览通过，七份整族、直接连接、CDC 方向的 SVG 与离线 HTML 样本与此前存档逐字节一致。

定向 CTest 串行通过 5 项，含 Strict CDC 夹具，耗时 26.01 秒。全量 CTest 串行通过 1,095 项，耗时 76.20 秒。签名应用只启动一个实例，主窗口连续可见四秒后正常退出。发布包的可执行文件摘要已更新，并通过 arm64 架构和严格签名校验。验证结束后无 OpenCDC 进程，临时 RAM 卷已卸载。
