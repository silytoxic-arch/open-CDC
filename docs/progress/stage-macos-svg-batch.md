# macOS 批量 SVG 示意图导出

基线 `22c0149` 为每一张 SVG 重新收集、排序和去重整个分析结果的路径时钟名。命令行的 `--schematic-dir` 在导出全部路径时会为每张图重复这一步。HTML 报告嵌入多张图时也会重复构建颜色表。

导出现在为一批图创建一个 SVG 渲染器，只对该结果的时钟名排序一次。只在当前图中出现的额外时钟，仍按图中节点的顺序分配颜色。上升沿和下降沿共享同名时钟的颜色，跨域边的颜色延续分析结果中的状态。

## 验证

调色板单元测试核对时钟名的字典序、边沿后缀和绘图之间的颜色隔离。两个生成的 Verilog 工程包含同一对异步时钟和独立的单级跨域连接，分别导出 1,000 和 5,000 张图。真实审查用例 `examples/cdc_advanced` 覆盖 FIFO、握手、复位和其他路径。其 16 张独立 SVG 和 HTML 内嵌图也与基线逐字节比较。

测速使用同一台 Apple Silicon Mac、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 的 Release 构建。按照交替顺序，各量三次，包含从加载工程到写完全部文件的时间。测试前先写入对应的输出目录再覆盖，避免把首次建文件的区别计入比较。

| SVG 张数 | 基线耗时中位数 | 候选耗时中位数 | 用户态 CPU 中位数（基线／候选） | 峰值 RSS 中位数（基线／候选） |
|---:|---:|---:|---:|---:|
| 1,000 | 0.32 s | 0.29 s | 0.07 s／0.04 s | 22.77 MB／22.38 MB |
| 5,000 | 2.23 s | 1.45 s | 0.89 s／0.21 s | 63.49 MB／67.80 MB |

两档共 6,000 张图逐文件一致。5,000 张图的端到端耗时中位数减少约 35%，高档样例峰值 RSS 的基线和候选区间相互重叠。这些数据来自单机和两档输入，批量写入仍受文件系统开销影响。

可按以下等效 Verilog 结构重建输入。实际脚本生成独立的实例声明，编号为 `u0` 到 `uN-1`。分别设定 `N=1000` 与 `N=5000`，以 `top` 作为工程顶层，加载源文件及以下 SDC。

```verilog
module lane(input wire a, b, d, output reg q);
    reg launch;
    always @(posedge a) launch <= d;
    always @(posedge b) q <= launch;
endmodule

module top #(parameter N = 1000)
    (input wire launch_clock, capture_clock, d, output wire [N-1:0] q);
    genvar i;
    for (i = 0; i < N; i = i + 1) begin : lanes
        lane u(launch_clock, capture_clock, d, q[i]);
    end
endmodule
```

```tcl
create_clock -name launch_clock -period 10 [get_ports launch_clock]
create_clock -name capture_clock -period 13 [get_ports capture_clock]
set_clock_groups -asynchronous -group launch_clock -group capture_clock
```

## 本地 macOS 构建

构建启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

9 项定向 CTest 和 982 项完整 CTest 全部通过，覆盖 CLI 批量导出、HTML 报告和桌面示意图导出。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 arm64、应用 ad hoc 签名和 SHA-256 校验。包内 CLI 各导出 16 张 SVG，全部与基线逐字节一致。包内应用还通过原生 Cocoa 示意图导出回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
/usr/bin/time -l build/bin/opencdc analyze bench.ocdc.json -q --schematic-dir svg
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/svg-batch-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/svg-batch-packages"
```
