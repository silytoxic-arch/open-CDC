# macOS 从时钟族总览复核 CDC 路径

基线 `75aea62` 的应用内 Family Overview 可比较各族的结果并打开族树。要复核某列的 CDC 计数，需要先进入时钟树，再打开该族的路径列表。

在 Family Overview 双击违规或待复核计数可打开该族对应类别的 CDC Paths。工具栏的 Review paths 可打开两类路径，有两类结果时下拉菜单也可单独选择。路径列表用所选族和状态限定范围，仍在 Family Overview 中查看。路径范围依据完整的总览数据，切回时钟树时保留此前的树筛选。零计数保持原有路径列表。仅有时钟分析时隐藏 CDC 路径操作。

## 本机验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.10.3，Release 配置，启用编译警告即错误。构建和回归使用本地内存卷。

```sh
export LC_ALL=en_US.UTF-8
export TMPDIR="$scratch/tmp"
cmake -S . -B "$build" -DOPENCDC_MACOS_SCRATCH_DIR="$scratch"
cmake --build "$build" --config Release --parallel 2
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error \
  -R '^gui\.(clock_(topology|pair_review|relation_sources)|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen "$gui" --clock-topology-test --screenshot "$preview/cam2dvi.png" "$project"
QT_QPA_PLATFORM=offscreen "$gui" --clock-pair-review-test "$mixed" --screenshot "$preview/mixed.png"
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
cmake --build "$build" --config Release --target opencdc-macos-app-checked
cmake -S . -B "$build" -DOPENCDC_MACOS_SCRATCH_DIR=
```

定向回归 5 项全部通过，用时 26.14 秒。混合判定夹具验证了双击计数、菜单分项和工具栏汇总三个入口，分别打开 1 条违规、1 条待复核路径或全部 2 条。即使先前的时钟树只显示待复核项，总览仍可打开违规路径。CDC Paths 和总览可同时查看，退出路径复核后恢复原有路径筛选。Cam2DVI 的总览预览仍显示原有的族和计数，选择 `clk` 后按钮显示 `Review paths (227)`。Cam2DVI、合成 CDC 和纯时钟三份总览 SVG 与基线逐字节一致。

全量 CTest 串行通过 1,098 项，用时 76.81 秒。发布的 arm64 应用通过严格签名校验。唯一的原生测试实例主窗口持续可见四秒，随后正常退出。验证后的进程清单为空，默认构建路径已恢复，内存卷已卸载。
