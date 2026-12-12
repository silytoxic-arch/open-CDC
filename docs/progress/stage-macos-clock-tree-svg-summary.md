# macOS 时钟树 SVG 页首摘要

基线 `05aaa6d` 的 Cam2DVI 时钟族导出将待核验时钟和 CDC 路径计数放在相邻的文字行中。要辨认哪类时序证据需要核验，需要浏览时钟卡片。该图有 1 个生成周期待核验的时钟和 227 条 CDC 待复核路径，两种读数对应不同对象。

整族和直接连接 SVG 在页首用独立的视觉标记显示需要核验的时钟数、CDC 违规数和 CDC 待复核路径数。页首列出可见时钟的时序原因及其出现次数。直接连接图明确说明 CDC 计数针对所选时钟。筛选后的整族图汇总仍可见的时钟和对应 CDC 状态，只有时钟分析的结果只显示时钟计数。屏幕阅读器可从 SVG 描述读到计数和原因。

## 本机验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.10.3，Release 配置，启用编译警告即错误。构建、回归和应用暂存使用本地内存卷。

```sh
export LC_ALL=en_US.UTF-8
export TMPDIR="$scratch/tmp"
cmake -S . -B "$build" -DOPENCDC_MACOS_SCRATCH_DIR="$scratch"
cmake --build "$build" --config Release --parallel 2
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error \
  -R '^gui\.(clock_(topology|pair_review|relation_sources)|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen "$gui" --clock-topology-test --screenshot "$preview/synthetic.png"
QT_QPA_PLATFORM=offscreen "$gui" --clock-topology-test --screenshot "$preview/cam2dvi.png" "$project"
qlmanage -t -s 1250 -o "$preview" "$preview/cam2dvi.svg" "$preview/synthetic-tree-timing-reasons.svg" \
  "$preview/cam2dvi-clock-context.svg"
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
cmake --build "$build" --config Release --target opencdc-macos-app-checked
cmake -S . -B "$build" -DOPENCDC_MACOS_SCRATCH_DIR=
```

定向回归通过 5 项，用时 24.81 秒。覆盖 Strict CDC 夹具、整族及直接连接图、按状态筛选的 SVG、真实路径的计数颜色和后台导出的快照。回归中的 SVG 读取器现在能读入换行文字使用的 `tspan`。

核对了三个 Quick Look 预览。Cam2DVI 整族图显示 1 个待核验时钟、0 条违规和 227 条待复核路径，并写明生成周期需要核验。`mem_clk` 的直接连接图明确限定 CDC 计数范围，三项计数均为 0。合成图显示 4 个待核验时钟及四种原因。比较新旧 SVG，三幅图的所有时钟卡片和 8、6、4 条箭头均保留原坐标。

全量 CTest 串行通过 1,098 项，用时 76.72 秒。签名的 arm64 应用只启动了一个测试实例，主窗口持续可见四秒后正常退出。签名校验通过，启动检查结束后没有 OpenCDC 应用进程。构建配置恢复默认路径，临时内存卷已卸载。
