# macOS 层次导航索引

基线 `e21ea26` 在从 CDC 路径跳到层次树时逐行查找实例。从树行筛选 CDC 路径时，也会逐项扫描设计 IR。大型流水线工程上的末尾实例和未命中查询需要扫描大部分层次树。

层次模型在载入当前分析结果时建立一份区分大小写的完整实例名索引。同一索引记录树行和对应的 IR 实例，两个导航方向共用。寄存器数和位数依照原有语义按模块体计算，树行按 IR 实例查表。只在展开结果中出现的树行仍可导航和查看源码。重新打开工程会丢弃旧索引，等待新结果。

## 回归和性能

`gui.hierarchy_lookup` 检查真实工程的根和末端行、未命中、模块列对应的 IR 身份、仅有展开结果的树行和工程重新打开后的旧索引。既有 Cocoa 自测继续核对大小写不同的实例、多层导航和成组复位的目的实例。

用 34,002 和 340,002 个实例的现有流水线工程做交替对照。每个构建、每个工程运行三次，每次重复查询根、末端和不存在的实例各 500 次。计时从结果已加载后开始，只覆盖索引查询和核对。它反映重复查找的成本，界面还需要展开祖先节点、绘制和滚动。

| 实例数 | 1,500 次查找中位数（基线／候选） | 整个自测中位数（基线／候选） | 峰值 RSS 中位数（基线／候选） |
|---:|---:|---:|---:|
| 34,002 | 32,964 µs／8 µs | 0.68 s／0.66 s | 437.60 MB／440.14 MB |
| 340,002 | 905,111 µs／11 µs | 5.36 s／4.44 s | 3,359.88 MB／3,357.51 MB |

整个自测包含分析、查询循环和工程重开。两档峰值 RSS 的三次测量区间均重叠。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

8 项定向 CTest、983 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与上一阶段本地 TGZ 中的二进制逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个本地包均通过 Apple Silicon 架构、应用 ad hoc 签名和 SHA-256 校验，包内应用均通过层次查找和端点导航的原生 Cocoa 自测。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --hierarchy-lookup-test ../worktree/tests/reference/instance-filter/project.ocdc.json
python3 ../worktree/tools/bench/gen_bench.py pipeline --stages 34000 --width 1 --out "$TMPDIR/opencdc-lookup-100k"
python3 ../worktree/tools/bench/gen_bench.py pipeline --stages 340000 --width 1 --out "$TMPDIR/opencdc-lookup-1m"
QT_QPA_PLATFORM=cocoa /usr/bin/time -l build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --hierarchy-lookup-test "$TMPDIR/opencdc-lookup-1m/bench.ocdc.json"
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/hierarchy-lookup-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/hierarchy-lookup-packages"
```
