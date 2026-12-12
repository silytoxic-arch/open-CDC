# macOS 时钟族总览 SVG

基线 `6262a1c` 的时钟树每次导出一个时钟族。要比较多族工程里的 CDC 违规、待复核路径和时钟时序核验项，需要依次切换时钟族。

Clock Tree 的 SVG 菜单新增全工程时钟族总览。每行显示时钟族全名、时钟数、待核验时钟数，以及已生成的 CDC 违规和待复核路径计数。行按违规、待复核路径、待核验时钟和时钟数依次排序，便于从上往下检查。跨族路径在它涉及的每个时钟族各计一次。同一族里的两个端点只计一次。总览依据本次完整分析生成，浏览不同族及设置状态筛选时仍可导出。长名称换行保留全名，导出沿用项目输入保护和后台写入。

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
qlmanage -t -s 1250 -o "$preview" "$preview/cam2dvi-project-overview.svg" "$preview/synthetic-project-overview.svg" \
  "$preview/synthetic-family-overview-clock-only.svg"
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
cmake --build "$build" --config Release --target opencdc-macos-app-checked
cmake -S . -B "$build" -DOPENCDC_MACOS_SCRATCH_DIR=
```

定向回归 5 项全部通过，用时 25.16 秒。测试覆盖无 CDC 结果时的图面、长名称、同族和跨族路径的计数、没有匹配项的当前族筛选、全项目范围，以及受保护输入文件。Quick Look 中的 Cam2DVI 总览列出 7 个时钟族、20 个时钟和 2 个待核验时钟。`clk` 和 `cmos_pclk` 两族涉及的待复核路径分别为 227 和 171 条。

使用与临时卷中本次构建的 CLI 拥有相同 SHA-256 的本地可执行文件重新分析 Cam2DVI。从新 JSON 按源时钟重建时钟族，将带下降沿标记的端点关联到对应时钟，再按照路径状态计算每族计数。七行的时钟数、违规数和待复核路径数均与 SVG 一致。

全量 CTest 串行通过 1,098 项，用时 76.73 秒。签名候选应用的唯一测试实例正常启动，主窗口持续可见四秒后退出。首次向本地发布目录复制时遇到磁盘空间不足。清理了 `cli.strict_cdc_check` 可重新生成的 1,929 份旧 JSON 测试报告后，使用 `opencdc-macos-app` 从同一构建重试打包并发布，沿用已通过的启动验证。发布的 arm64 应用通过严格签名校验。进程清单为空，默认构建路径已恢复，临时内存卷已卸载。
