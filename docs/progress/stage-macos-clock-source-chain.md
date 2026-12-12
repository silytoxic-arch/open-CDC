# macOS 时钟树来源链高亮

基线 `6cfa243` 选中时钟后会加粗该卡片。分支共用干线时，从派生时钟追溯到来源要逐段观察连线，再辨认中途有哪些兄弟分支。

完整时钟树使用蓝色底线标出所选时钟到可见源时钟的连线。共用干线只高亮从该时钟往上游所经过的区段。直接连接图在所选时钟和直接来源之间做相同标记。蓝色标记位于连线下层，箭头及表示时序待核验的琥珀色虚线继续可见。SVG 保存导出发起时的来源链，并在页首显示对应图例。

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
qlmanage -t -s 1250 -o "$preview" "$preview/cam2dvi-source-chain.svg" "$preview/cam2dvi-clock-context.svg" \
  "$preview/synthetic-tree-source-chain.svg"
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
cmake --build "$build" --config Release --target opencdc-macos-app-checked
cmake -S . -B "$build" -DOPENCDC_MACOS_SCRATCH_DIR=
```

定向回归 5 项全部通过，用时 25.33 秒。回归核对了共享干线的高亮区段、无来源时钟的行为、直接连接视图的单段高亮和后台导出。Quick Look 中的 Cam2DVI 整族图和直接连接图均标出 `clk → mem_clk`。合成图标出 `REF & OSC → candidate → candidate_div`，两个待核验的箭头仍带虚线，另一条分支保持普通线型。对照基线，未选中时的 Cam2DVI 整族 SVG 在统一临时原语文件路径后内容逐字节一致，三份 CDC 方向 SVG 也逐字节一致。

全量 CTest 串行通过 1,098 项，用时 76.64 秒。签名 arm64 应用只启动了一个测试实例，主窗口持续可见四秒后正常退出。部署后通过严格签名校验，进程清单为空。构建配置恢复默认路径，内存卷已卸载。
