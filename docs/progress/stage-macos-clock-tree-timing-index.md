# macOS 时钟树 SVG 待核验索引

基线 `d25176c` 的 Cam2DVI 整族 SVG 页首显示一个待核验时钟和生成周期未验证的原因。要找出具体是 `clk_74_25`，仍需要往下找到相应的卡片。多个时钟遇到相同原因时也需要逐一浏览。

现在时钟树 SVG 按“时钟全名 — 时序原因”显示当前图中的待核验条目。选中的时钟优先显示。页首最多使用五行，可以换行保留长名称。超出页首空间的条目在图下列出完整名称和原因，页首显示剩余数量和原因分类的计数。图下条目也带有卡片中显示的相应缩写，便于和树上的文字核对。完整时钟族、筛选结果和直接连接图分别根据各自的可见时钟生成索引。

## 本机验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.10.3，Release 配置，启用编译警告即错误。构建和测试使用本地内存卷。

```sh
export LC_ALL=en_US.UTF-8
export TMPDIR="$scratch/tmp"
cmake -S . -B "$build" -DOPENCDC_MACOS_SCRATCH_DIR="$scratch"
cmake --build "$build" --config Release --parallel 2
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error \
  -R '^gui\.(clock_(topology|pair_review|relation_sources)|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen "$gui" --clock-topology-test --screenshot "$preview/synthetic.png"
QT_QPA_PLATFORM=offscreen "$gui" --clock-topology-test --screenshot "$preview/cam2dvi.png" "$project"
qlmanage -t -s 1250 -o "$preview" "$preview/cam2dvi.svg" "$preview/synthetic-tree-timing-overflow.svg"
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
cmake --build "$build" --config Release --target opencdc-macos-app-checked
cmake -S . -B "$build" -DOPENCDC_MACOS_SCRATCH_DIR=
```

定向回归 5 项全部通过，用时 25.25 秒。回归覆盖所选时钟排在页首、长名称换行、包含 XML 特殊字符的名称，以及七个相同原因的时钟分布在页首和图下且名称不重复。检查了整族、直接连接和合成图的 Quick Look 预览。Cam2DVI 页首显示 `clk_74_25 — Generator period unverified`。对照基线的 Cam2DVI 整族图和直接连接图，两份 SVG 的状态计数、时钟卡片和箭头坐标一致。

最终全量 CTest 串行通过 1,098 项，用时 76.62 秒。签名 arm64 应用启动了一个测试实例，主窗口连续可见四秒后正常退出。部署后严格签名校验通过，应用进程清单为空，默认构建路径已恢复，内存卷已卸载。
