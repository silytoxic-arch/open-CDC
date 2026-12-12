# macOS 示意图源码位置索引

基线 `f63feb2` 延迟建立名称索引，第一次确有源码位置需要补查时，仍会为设计的每个节点建立一项。在含 1,020,006 个节点和一条两级同步器路径的流水线工程上，第二级触发这项操作。

候选版保留延迟建立机制。路径数不超过节点数的四分之一时，只为可能缺少位置的端点、逻辑、同步级和重汇聚节点收集名称。路径更密集时，用一次遍历建立完整索引，省去收集候选名称的开销。索引沿用分析结果的节点次序，重名时保留最早的匹配。部分索引记录缺失的候选名称，也允许按原始名称回查其他节点。

## 回归和测量

单元测试核对了重复名称、带位选择的同步级、缺失源码的端点和组合逻辑，以及没有位置的重汇聚节点。现有异步 FIFO 测试核对真实同步级的源码位置。原生 Cocoa 测试核对第一张图与导出操作，另对比首图 SVG 校验值。

疏路径样例从前一阶段的百万节点同步复位流水线生成，另加一个 `src_clk` 到 `clk` 的两级同步器。密集样例使用扩展的 Gray 同步器组，共 4,104 条路径。每种样例两版交替运行三次。计时从分析结束后开始，含载入示意图结果和生成首图。进程峰值 RSS 由系统 `time -l` 记录。

| 样例 | 载入到首图中位数（基线／候选） | 整进程峰值 RSS 中位数（基线／候选） |
|---|---:|---:|
| 1,020,006 个节点，1 条路径 | 89.766 ms／10.277 ms | 3,281.81 MB／3,288.09 MB |
| 8,213 个节点，4,104 条路径 | 5.617 ms／5.468 ms | 120.72 MB／128.65 MB |

疏路径样例耗时减少约 89%。密集样例的耗时区间重叠。两类首图的 SVG 校验值各自与基线一致。整进程峰值 RSS 的两项中位数均略高，计入前端和分析阶段。

复现疏路径样例时，在同步复位流水线顶层增加输入 `src_clk`、输出 `sync_out`，在流水线生成语句后实例化 `crossing_tail u_tail(src_clk, clk, d, sync_out)`。SDC 中为 `src_clk` 设置 13 ns 周期，并将两个时钟设为异步组。

```verilog
module crossing_tail(input wire src_clk, clk, d, output wire q);
    reg sent;
    (* ASYNC_REG = "TRUE" *) reg meta, settled;
    always @(posedge src_clk) sent <= d;
    always @(posedge clk) begin meta <= sent; settled <= meta; end
    assign q = settled;
endmodule
```

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

16 项定向 CTest、988 项完整 CTest 和原生 Cocoa 自测均通过。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 Apple Silicon 架构、应用 ad hoc 签名和 SHA-256 校验。包内应用均分析了百万节点两级同步器样例，首图校验值与基线一致。包内 CLI 的既有 16 张 SVG 回归也通过。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --schematic-index-test ../worktree/examples/cdc_advanced/cdc_advanced.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/schematic-location-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/schematic-location-packages"
```
