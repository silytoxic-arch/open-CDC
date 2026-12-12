# macOS 时钟树卡片的时序复核原因

基线 `7e24647` 用同一个 “Timing to verify” 标签显示直接时序问题和上游时序不确定性。静态预览中，生成时钟的周期问题和继承该问题的派生分支无法从卡片文字区分。新增的时钟树回归断言复现了这一点。

桌面时钟树、整族 SVG 和直接连接 SVG 都在卡片顶部显示具体原因。标签来自分析结果的时钟主源状态、生成周期状态和源时钟链。时钟自身的主源问题优先显示。由源时钟传下来的生成周期不确定性标为上游时序未验证。缺少周期值时保留周期未知提示。

## 本机验证

环境为 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3 和 Release 配置，启用编译警告即错误。

```sh
export LC_ALL=en_US.UTF-8
preview="$PWD/macos-clock-tree-timing-reasons/preview"
mkdir -p "$preview"
cmake --build build --config Release --target opencdc-gui --parallel 3
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error -R '^gui\.(clock_(topology|pair_review|relation_sources)|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot "$preview/synthetic.png"
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot "$preview/cam2dvi.png" "$PWD/case-coverage-three/cam2dvi.ocdc.json"
qlmanage -t -s 1150 -o "$preview" "$preview/synthetic-tree-timing-reasons.svg" "$preview/cam2dvi.svg"
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
OPENCDC_MACOS_STAGING_ROOT="$workspace" cmake --build build --config Release --target opencdc-macos-app-checked
```

时钟树回归覆盖生成周期、上游继承、时钟复用选择、采样周期冲突、断开的主时钟环和周期未知。Quick Look 中的合成用例显示了四种具体原因，Cam2DVI 的 `clk_74_25` 显示生成周期未验证。Cam2DVI 的箭头、卡片边界和四条 DDR 通道全名与基线一致。四份 CDC 方向图和离线 HTML 样本与基线逐字节一致。

定向 CTest 通过 5 项，含 Strict CDC 夹具，耗时 25.25 秒。全量 CTest 串行通过 1,095 项，耗时 76.19 秒。签名应用只启动了一个实例，主窗口连续可见四秒后正常退出。发布后的可执行文件摘要已更新，应用通过 arm64 架构和严格签名校验。验证结束后无 OpenCDC 进程，临时 RAM 卷已卸载。
