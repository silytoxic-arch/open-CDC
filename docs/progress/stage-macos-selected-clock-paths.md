# macOS 时钟树的所选时钟路径入口

基线 `8d2463f` 的时钟族视图在选中名称旁提供复制按钮。该时钟的 CDC 路径从卡片菜单或 Return 打开。时钟树回归用例复现了所选名称旁缺少路径入口的情况。

所选时钟的路径按钮显示当前范围内的路径数量，点击后打开 CDC Paths 与相应原理图。所选时钟同时有违规和待复核路径时，按钮菜单提供按状态打开的动作。家族视图沿用当前状态筛选，直接连接图使用该时钟自身的发现范围。当前范围为零时，所选时钟只保留名称和复制按钮。家族路径保留在时钟族摘要旁。

## 本机验证

环境为 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3 和 Release 配置，启用编译警告即错误。

```sh
export LC_ALL=en_US.UTF-8
preview="$PWD/macos-selected-clock-paths/preview"
mkdir -p "$preview"
cmake --build build --config Release --target opencdc-gui --parallel 3
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error -R '^gui\.(clock_(topology|pair_review|relation_sources)|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot "$preview/synthetic.png"
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test "$PWD/build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json" --screenshot "$preview/mixed.png"
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
OPENCDC_MACOS_STAGING_ROOT="$workspace" cmake --build build --config Release --target opencdc-macos-app-checked
```

合成用例核对所选时钟的零结果、单一状态、直接连接范围以及 Return 快捷键。混合判定工程用例从新入口打开两条路径，也分别从菜单打开违规和待复核路径，并核对 CDC Paths、原理图和恢复原路径筛选。两种界面预览验证了带数量的直接按钮和双状态菜单入口。八份时钟族、直接连接、方向 SVG 与离线 HTML 样本与基线逐字节一致。

定向 CTest 串行通过 5 项，含 Strict CDC 夹具，耗时 25.33 秒。全量 CTest 串行通过 1,095 项，耗时 77.02 秒。签名应用只启动一个实例，主窗口连续可见四秒后正常退出。发布包的可执行文件摘要已更新，并通过 arm64 架构和严格签名校验。验证结束后无 OpenCDC 进程，临时 RAM 卷已卸载。
