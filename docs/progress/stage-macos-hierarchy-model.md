# macOS 大型设计的层次树载入

基线 `f024156` 为一个实例预先创建一个 Qt 树条目并格式化各列。候选版使用 Qt 项模型引用展开结果，视图按需读取实例名、模块、寄存器统计、CDC 路径和问题数。寄存器位数按模块体计算一次。树的行顺序、默认展开层数、源位置跳转及按实例查看 CDC 路径沿用原有行为。

GUI 回归核对了根和子行与展开结果的一致性、同级行次序、多层父子索引、寄存器列、CDC 路径筛选及从模块列跳转到原始代码。切换工程时，旧模型索引失效，树被清空。

## 同机性能测量

使用既有流水线生成器构建 34,000 和 340,000 级的样例。使用同一台 Apple Silicon Mac、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3 和 Release 构建。在 Cocoa 上交错运行基线和候选。就绪时间来自 GUI 自测，从调用后台分析开始到结果视图填充完成。峰值 RSS 来自 `/usr/bin/time -l`，单位换算为十进制 MB。两档样例均包含一个 CDC 路径。

| 样例 | 基线就绪中位数 | 候选就绪中位数 | 就绪时间降幅 | 基线／候选峰值 RSS 中位数 |
|---|---:|---:|---:|---:|
| 34,000 级 | 1.150 s | 0.375 s | 67.4% | 429.4／428.4 MB |
| 340,000 级 | 11.580 s | 4.130 s | 64.3% | 3355.0／3352.2 MB |

每个构建和每档样例运行三次，上表取中位数。两档进程峰值 RSS 均在运行间的波动范围内。

```sh
python3 tools/bench/gen_bench.py pipeline --stages 34000 --width 1 --out "$TMPDIR/opencdc-pipe-100k"
python3 tools/bench/gen_bench.py pipeline --stages 340000 --width 1 --out "$TMPDIR/opencdc-pipe-1m"
QT_QPA_PLATFORM=cocoa /usr/bin/time -l "$OPENCDC_GUI" --smoke-test "$TMPDIR/opencdc-pipe-1m/bench.ocdc.json"
```

## 本地 macOS 构建与验证

938 项本机 CTest 全部通过。另在 Cocoa 中打开包含两个根、其中一个有多层子实例的工程，GUI 自测通过。修改前后的 CLI 二进制逐字节一致。软件版本为 0.96.1，Strict CDC 策略为 152。

只读挂载 DMG 并完整解包 TGZ。两个本地产物均通过 arm64、应用 ad hoc 签名和 SHA-256 校验。包内 Cocoa 桌面端通过常规启动、层次树导航、工程编辑和严格验收自测，CLI 通过既有验收、导入和豁免回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/hierarchy-model-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/hierarchy-model-packages"
```
