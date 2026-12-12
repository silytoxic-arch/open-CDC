# macOS CDC 混合方向箭头

基线 `3c6cf36` 的混合方向显示违规和待复核计数，但箭头只画红色实线。离屏回归用已分析的混合工程复现了桌面图中的线型缺失。

方向图用红色实线标记违规，用琥珀色虚线标记待复核。混合方向中的虚线与实线平行，并在同一个箭头处收尾。稍加粗的描边在窄面板按宽缩放时也能辨认。桌面图、当前页 SVG、单方向 SVG 和离线 HTML 共用绘制逻辑。筛选为单一判定时只会绘制对应的线型。

## 本机验证

环境为 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3 和 Release 配置，启用编译警告即错误。

```sh
export LC_ALL=en_US.UTF-8
cmake --build build --config Release --target opencdc-gui --parallel 3
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error -R '^gui\.(clock_(topology|pair_review|relation_sources)|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test "$PWD/build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json" --screenshot "$preview/mixed.png"
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot "$preview/cam2dvi.png" "$PWD/case-coverage-three/cam2dvi.ocdc.json"
qlmanage -t -s 980 -o "$preview/quicklook" "$preview/mixed-mixed.svg"
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
OPENCDC_MACOS_STAGING_ROOT="$workspace" cmake --build build --config Release --target opencdc-macos-app-checked
```

混合方向回归核对实线、虚线和唯一的箭头，以及 SVG 与 HTML 中的相同标记。仅待复核的离线报告只包含琥珀色虚线，违规筛选的 SVG 只包含实线。macOS 快速查看缩略图显示完整的两端、计数和混合箭头。Cam2DVI 的真实工程时钟树、方向图和离线报告也完成了生成。

针对性 CTest 串行通过 5 项，含 Strict CDC 夹具，用时 26.09 秒。全量 CTest 串行通过 1097 项，用时 78.27 秒。混合用例和 Cam2DVI 的六份 SVG 与基线存档逐项核对了标题、说明、计数与箭头端点。混合样本多显示一条虚线。更新后的 arm64 本地签名包只启动了一个实例，主窗口连续可见四秒后正常退出，检查结束后无 OpenCDC 进程。
