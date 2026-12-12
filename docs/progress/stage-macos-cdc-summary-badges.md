# macOS CDC 方向图摘要状态标记

基线 `1046e80` 的桌面方向图使用带状态颜色的箭头和计数标签，顶部摘要统一使用普通文字。在混合判定工程中新增回归，复现摘要无法直接按状态颜色辨认的问题。

摘要中的非零违规和待复核计数使用与箭头标签一致的前景色和底色。多页时，标签分别显示在当前页和全部匹配方向的行内。状态筛选决定每行显示的计数。摘要文字仍包含方向范围和状态名称，适合不靠颜色区分状态的读者。标签底色使用 Qt 富文本支持的前景和背景格式。 [Qt 富文本 HTML 支持](https://doc.qt.io/qt-6/richtext-html-subset.html)

## 本机验证

环境为 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3 和 Release 配置，启用编译警告即错误。

```sh
export LC_ALL=en_US.UTF-8
cmake --build build --config Release --target opencdc-gui --parallel 3
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error -R '^gui\.(clock_(topology|pair_review|relation_sources)|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot "$preview/synthetic.png"
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test "$PWD/build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json" --screenshot "$preview/mixed.png"
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
OPENCDC_MACOS_STAGING_ROOT="$workspace" cmake --build build --config Release --target opencdc-macos-app-checked
```

离屏回归解析混合工程的 Qt 摘要，确认红色和琥珀色计数的前景与背景格式和箭头一致。分页测试核对违规筛选下当前页 16 条、全部匹配方向 18 条的摘要顺序和标签。待复核分页预览显示末页 1 条、筛选总数 19 条。将混合、分页、长名称和状态索引的六份 SVG 或 HTML 与此前样本逐字节核对，结果一致。

针对性 CTest 串行通过 5 项，含 Strict CDC 夹具，用时 24.99 秒。全量 CTest 串行通过 1097 项，用时 77.79 秒。arm64 本地应用签名校验通过，唯一的原生测试实例主窗口连续可见四秒后正常退出。检查结束后无 OpenCDC 进程。
