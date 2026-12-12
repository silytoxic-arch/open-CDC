# macOS 示意图名称索引

基线 `94ff765` 在载入每份 CDC 结果时复制所有节点名并建立索引。实际只有在待绘节点缺少源码位置、需要按名称回查时会访问该索引。两个流水线工程各保留 1,020,003 个节点，其中一个没有跨域，另一个有一条复位跨域。基线仍为两者建立完整索引。

没有跨域路径的结果直接显示空示意图。有路径时先建立按目的端和引脚组织的路径索引。若图中的节点需要补查源码位置，再为该分析结果建立一次名称索引。索引引用只读结果中的名称。同步级回查继续按原顺序取得位置，切换结果时会释放旧索引。

## 回归与测量

`gui.schematic_index` 验证真实工程的第一张图、分析结果清除后禁用导出，以及没有跨域时的空视图。FIFO 示意图单元测试逐项核对第二同步级的源码位置，重复构图时得到相同结果。

百万节点流水线基于仓库的 340,000 级流水线生成器。零路径版本将复位相关时序块改为同步采样。每个版本和样例交替运行三次。示意图发布计时从分析结束后开始，第一张图计时覆盖图模型、布局和 Qt 场景生成。另用系统 `time -l` 记录整个进程的峰值 RSS。

| 样例 | 载入与首图合计中位数（基线／候选） | 整进程峰值 RSS 中位数（基线／候选） |
|---|---:|---:|
| 零跨域路径 | 145.339 ms／0.012 ms | 3,276.14 MB／3,291.40 MB |
| 一条复位跨域 | 182.355 ms／0.309 ms | 3,330.34 MB／3,347.17 MB |

首图的 SHA-256 在所有轮次相同。`287310bcaf13c242790050fe044e57cdf4194e9806425bde0f00ad39ebe1693b` 整进程的峰值 RSS 中位数略高，计入前端和分析阶段。另有 FIFO 回归覆盖名称回查。百万节点样例的首图未触发该回查，未单独测量百万节点名称索引的初始化时间。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

15 项定向 CTest、987 项完整 CTest 和原生 Cocoa 自测均通过。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 Apple Silicon 架构、应用 ad hoc 签名和 SHA-256 校验，并使用包内应用通过首图、空结果及导出控件的原生 Cocoa 回归。包内 CLI 的 `cdc_advanced` 样例导出 16 张 SVG，逐张与既有参考一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --schematic-index-test ../worktree/examples/cdc_advanced/cdc_advanced.ocdc.json
bench=$(mktemp -d)
python3 ../worktree/tools/bench/gen_bench.py pipeline --stages 340000 --width 1 --out "$bench/one"
mkdir "$bench/zero"
cp "$bench/one/clocks.sdc" "$bench/one/bench.ocdc.json" "$bench/zero/"
sed -e 's/posedge clk or negedge rst_n/posedge clk/' \
    -e 's/posedge clk or negedge rst_in_n/posedge clk/' "$bench/one/design.v" > "$bench/zero/design.v"
QT_QPA_PLATFORM=cocoa /usr/bin/time -l build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --schematic-index-test "$bench/one/bench.ocdc.json"
QT_QPA_PLATFORM=cocoa /usr/bin/time -l build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --schematic-index-test "$bench/zero/bench.ocdc.json"
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/schematic-index-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/schematic-index-packages"
```
