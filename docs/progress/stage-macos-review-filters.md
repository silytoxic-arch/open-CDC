# macOS 大型工程审查筛选

基线 `2ba2e1a` 在每次重新筛选时，会为每条候选路径或违规命中转换时钟名、状态或规则编号。路径文本搜索也为每个候选的源、目的或跨越信号构造 Qt 字符串。

路径和违规代理模型按筛选操作转换一次选定值，随后直接比较分析结果中的 UTF-8 元数据。时钟筛选继续按基本时钟名匹配两端，包含该时钟的不同边沿。路径文本搜索在查询和名称同为 ASCII 时使用 Qt 的无分配视图。涉及非 ASCII 字符时仍由 Qt 按原规则进行不区分大小写的字面匹配。

## 回归与测速

`gui.review_filters` 将实际时钟筛选的路径数和命中数与基线 Qt 对照计算比较，将文本筛选的可见路径 ID 逐项核对。Unicode 用例覆盖 Å、中文、希腊字母及 Kelvin 符号与 ASCII 字母之间的大小写匹配。未命中的查询清除选中项。

使用仓库的 SoC 生成器，样例包含 17,788 条路径和 133 个规则命中。每个构建轮流在同一台 Mac 上运行五次。每轮在结果已加载后，测量 12 次时钟切换（路径表和违规表一起切换），以及 12 次无匹配的文本搜索。计时覆盖 Qt 筛选和选择更新。

| 操作 | 基线中位数 | 候选中位数 |
|---|---:|---:|
| 两张表的时钟切换 | 24.085 ms | 8.589 ms |
| 无匹配的路径文本搜索 | 66.455 ms | 31.144 ms |

这些数字覆盖该样例中的整批操作。Unicode 路径走完整的 Qt 文本匹配流程，未单独测速。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

11 项定向 CTest、985 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与上一阶段本地 TGZ 中的二进制逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 Apple Silicon 架构、应用 ad hoc 签名和 SHA-256 校验。包内原生应用通过时钟筛选、Unicode 字面匹配和可见路径 ID 核对。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
python3 ../worktree/tools/bench/gen_bench.py soc --domains 8 --blocks 1250 --out "$TMPDIR/opencdc-review-soc"
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --review-filter-test "$TMPDIR/opencdc-review-soc/bench.ocdc.json"
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/review-filters-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/review-filters-packages"
```
