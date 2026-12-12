# macOS 应用内时钟族总览

基线 `777daef` 的全工程总览以 SVG 文件呈现。复核时需要在应用和导出图之间切换，才能打开总览中看到的时钟族。

Clock Tree 的视图选择器现在提供 Family Overview。应用内列表与 SVG 共用时钟族、时钟核验和 CDC 计数及排序。选择一行后，可通过 Open family、回车或双击打开该族的完整时钟树，并定位到源时钟。重跑分析时会尝试重新定位上次选择的时钟族。只有时钟分析结果时，表格显示时钟分析字段。总览模式的 SVG 按钮直接导出全工程总览。

## 本机验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.10.3，Release 配置，启用编译警告即错误。构建和回归使用本地内存卷。

```sh
export LC_ALL=en_US.UTF-8
export TMPDIR="$scratch/tmp"
cmake -S . -B "$build" -DOPENCDC_MACOS_SCRATCH_DIR="$scratch"
cmake --build "$build" --config Release --parallel 2
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error \
  -R '^gui\.(clock_(topology|pair_review|relation_sources)|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen "$gui" --clock-topology-test --screenshot "$preview/synthetic.png"
QT_QPA_PLATFORM=offscreen "$gui" --clock-topology-test --screenshot "$preview/cam2dvi.png" "$project"
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
cmake --build "$build" --config Release --target opencdc-macos-app-checked
cmake -S . -B "$build" -DOPENCDC_MACOS_SCRATCH_DIR=
```

定向回归 5 项全部通过，用时 25.45 秒。验证了应用内排行榜和 SVG 数据一致、纯时钟分析时的显示、用按钮和回车分别进入完整时钟树，以及刷新后保留选中的时钟族和手动调整的列宽。Cam2DVI 应用内预览同屏显示 7 个时钟族、20 个时钟和 2 个待核验时钟。Cam2DVI 总览 SVG、合成 CDC 总览 SVG 和纯时钟总览 SVG 均与基线逐字节一致。

全量 CTest 串行通过 1,098 项，用时 75.71 秒。签名 arm64 应用仅启动一个测试实例，主窗口持续可见四秒后正常退出。发布后通过严格签名校验，进程清单为空。默认构建路径已恢复，临时内存卷已卸载。
