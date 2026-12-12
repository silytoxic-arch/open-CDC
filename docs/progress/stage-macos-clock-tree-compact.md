# macOS 时钟树紧凑布局

基线 `82e2330` 为每个叶时钟预留一整行，再从这些行定位其源时钟。Cam2DVI 的短分支因此排到多个深层 DDR 时钟之后，纵向跨过大片空白。直接连接图为所有卡片预留了带 CDC 标记的高度，普通卡片间也会累积空白。

完整时钟族现在按列计算相邻子树的占用范围。只有在两棵子树占用同一列时，才为它们保留卡片间距。源时钟继续对准其首尾直接派生时钟的中点，同一列的分支连线各自占用独立区间。桌面视图和 SVG 使用同一布局。直接连接图按实际卡片高度排列，带 CDC 状态标记的卡片获得相应空间。筛选视图使用当前可见的时钟和状态标记重新计算间距。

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
qlmanage -t -s 1250 -o "$preview" "$preview/cam2dvi.svg" "$preview/cam2dvi-clock-context.svg" \
  "$preview/synthetic-tree-compact.svg"
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
cmake --build "$build" --config Release --target opencdc-macos-app-checked
cmake -S . -B "$build" -DOPENCDC_MACOS_SCRATCH_DIR=
```

定向回归 5 项全部通过，用时 25.34 秒。合成图包含 13 个时钟和 12 条来源箭头，覆盖宽浅分支、较深分支、不同卡片高度及按违规筛选的布局。单独编译布局算法并验证 3,000 棵随机树和一条 100,000 个时钟的链，核对布局边界、同列卡片间距和分支线的分离。

Quick Look 中，Cam2DVI 整族 SVG 高度从 1,444.7 降到 1,107.2 个 SVG 单位，缩短 23.4%。`mem_clk` 的直接连接图高度从 1,170.0 降到 1,093.0 个 SVG 单位，缩短 6.6%。比对两份导出前后的时钟卡片文字、每条箭头的来源和接收端，以及状态计数，结果一致。另核对了合成图的分支顺序和红色违规标记位置。

全量 CTest 串行通过 1,098 项，用时 76.86 秒。签名 arm64 应用只启动了一个测试实例，主窗口持续可见四秒后正常退出。部署后应用通过严格签名校验，进程清单为空。构建配置已恢复默认路径，内存卷已卸载。
