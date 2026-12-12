# 性能基准

本页记录 OpenCDC Analyzer 在大规模生成设计上的耗时和内存，并说明如何复现。所有数字都是实测值，测量命令见第 4 节。

## 1. 测试设计

用 `tools/bench/gen_bench.py` 生成，生成器是确定性的（相同参数生成的文件完全相同）。

| 名称 | 生成命令 | 寄存器 | 寄存器位 | CDC 路径 |
|---|---|---|---|---|
| soc_4x128 | `soc --domains 4 --blocks 128` | 4,788 | 21,640 | 784 |
| soc_100k | `soc --domains 8 --blocks 1250` | 102,378 | 451,406 | 17,788 |
| soc_800k | `soc --domains 8 --blocks 10000` | 818,772 | 3,610,100 | 142,199 |
| soc_1m | `soc --domains 8 --blocks 12500` | 1,023,456 | 4,512,544 | 177,745 |
| pipe_1m | `pipeline --stages 340000 --width 1` | 1,020,001 | 1,020,002 | 1 |

`soc` 设计：
- D 个异步时钟域（`create_clock` + `set_clock_groups -asynchronous`），每个域有 B 个数据通路块，每个域有一个复位同步器。
- 第 d 个域的第 i 块，经下面一种链路把数据送到第 d+1 个域的第 i 块：
  - 默认是两级同步的 valid 加受限定数据总线；
  - 每第 16 块改用 Gray 指针异步 FIFO；
  - 每第 64 块是故意的错误（未同步的总线，命中 CDC-003）。

因此 `soc` 设计包含受限定数据、toggle、Gray、异步 FIFO、复位同步器和违规路径，分析器的每个阶段都会实际工作。

`pipe_1m` 是单时钟、深层次的流水线（34 万个实例），用来测试纯规模下前端和图构建的开销。

## 2. 结果（版本 0.7.0）

测试机：Linux x64，2 个 vCPU，7 GB 内存；GCC 13.3，Release（`-O2`）。分析是单线程的。

| 设计 | 前端 | 时钟分析 | CDC 分析 | 总耗时（仅分析） | 峰值内存 | 总耗时（加 JSON+HTML+CSV） | JSON 大小 | 峰值内存（加报告） |
|---|---|---|---|---|---|---|---|---|
| soc_4x128 | 0.03 s | 0.00 s | 0.02 s | 0.1 s | 23 MB | 0.1 s | 7 MB | 27 MB |
| soc_100k | 0.41 s | 0.05 s | 0.84 s | 1.5 s | 271 MB | 4.3 s | 144 MB | 271 MB |
| soc_800k | 3.27 s | 0.58 s | 8.81 s | 14.1 s | 2.0 GB | 23.3 s | 624 MB | 2.0 GB |
| soc_1m | 4.39 s | 0.92 s | 11.48 s | 18.8 s | 2.6 GB | 30.5 s | 758 MB | 2.6 GB |
| pipe_1m | 7.05 s | 0.46 s | 1.36 s | 9.6 s | 2.9 GB | 13.6 s | 181 MB | 2.9 GB |

- 表中"CDC 分析"指 CDC 路径分析阶段，包括图构建、跨域搜索、同步器识别、协议识别和重汇聚分析。规则检查和豁免应用都在 0.1 s 以内，未单独列出。
- 内存约为每个寄存器 2.5 KB，其中大部分用于 slang 的语法树和语义模型。写报告不再增加峰值内存：JSON 是流式写出的。

### GUI（无头自测，`opencdc-gui --smoke-test`）

| 设计 | 分析并填充全部视图 | 峰值内存 |
|---|---|---|
| soc_100k | 3.1 s | 474 MB |
| soc_1m | 22.3 s | 3.1 GB |

## 3. 本阶段的优化

| 问题 | 修改前 | 修改后 |
|---|---|---|
| 握手/FIFO 识别：每条受限定数据路径都扫描全部路径找应答，复杂度 O(Q×P)。改为按源寄存器和时钟对建索引；应答候选所需的下游读者一次预取（每层一次全图扫描，而不是每条路径一次）。 | soc_100k 的 CDC 分析 3.8 s | 0.84 s |
| JSON：整份结果先建成 DOM 再输出。 | soc_100k 峰值 931 MB | 271 MB（逐条流式写出，输出与原来逐字节相同） |
| HTML：每条路径都输出详情（soc_1m 时 390 MB）。 | 390 MB | 3 MB（超过 `maxPaths`=5000 时只列需要关注的路径；CSV 和 JSON 仍包含全部路径） |
| GUI 路径表、违规表：每个单元格一个 `QTableWidgetItem`。 | soc_1m 的视图填充超过 15 s，峰值 5.1 GB | 改为 model/view，不复制数据 |
| GUI 报告页：同步结构表在 QTextEdit 中列出 17 万行。 | 约 12 s | 超过 300 个结构时按类型汇总 |
| slang 的 generate 步数上限（131072）使 34 万次迭代的 generate 被判为死循环。 | pipe_1m 无法分析 | 上限提高到 2²⁴ |

## 4. 复现

```sh
python3 tools/bench/gen_bench.py soc --domains 8 --blocks 1250 --out bench/soc_100k
opencdc analyze bench/soc_100k/bench.ocdc.json -q            # 每个阶段的耗时会打印出来
opencdc analyze bench/soc_100k/bench.ocdc.json -q --json r.json --html r.html --csv csv/
```

在 Linux 上可以用 `/usr/bin/time -v` 测峰值内存（"Maximum resident set size"）；在 Windows 上可以用 PowerShell 的 `Measure-Command` 和任务管理器。

## 5. 回归测试

CTest 中的 `bench.generate_soc` 和 `cli.bench_soc`（标签 `bench`）生成 soc_4x128，并检查寄存器数、路径数、各类同步器数量和 CDC-003 命中数完全一致。耗时回归不纳入 CTest（CI 机器的速度不稳定），大规模基准按第 4 节手动运行。

## 6. 已知限制

- 分析是单线程的。前端约占总耗时的 25–70%（取决于实例数），不在本项目控制之内。
- 超过约 300 万个寄存器时，7 GB 内存的机器会耗尽内存（`soc --blocks 40000` 实测在约 6 GB 时被系统终止）。
- 0.7.0 的 GUI 能显示 17 万条路径。当时的层次树为每个实例创建一个条目，34 万个实例时填充约需 2 s。最新 macOS 层次树的同机对照见 [层次树性能阶段记录](progress/stage-macos-hierarchy-model.md)。

## 7. 接手后的规模复测（2026-11-29）

开发构建：`2eeb5ca` 加本地 Intel RX 模型改动；尚未发布新版本。机器为 Apple Silicon `Mac16,10`，10 个逻辑 CPU、32 GiB 内存，macOS 15.3.1；AppleClang 17.0.0，CMake Release（`-O3 -DNDEBUG`），GUI 关闭。

| 设计 | 寄存器 | CDC 路径 | 已同步 / 未同步 | CLI 总耗时 | 峰值 RSS（十进制 MB） |
|---|---:|---:|---:|---:|---:|
| soc_100k | 102,378 | 17,788 | 17,655 / 133 | 0.60 s | 351.08 |
| soc_1m | 1,023,456 | 177,745 | 176,380 / 1,365 | 20.37 s | 2,447.15 |

两项均为 0 分析错误、0 告警，故意植入的 CDC 违规导致 CLI 退出 3。寄存器/路径数与生成设计的既有基准一致。未输出完整 JSON/HTML/CSV，本次不代表报告导出或 GUI 的性能。

复现：使用第 4 节的生成命令，`/usr/bin/time -l <Release bin>/opencdc analyze <project> -q`。macOS 的 `maximum resident set size` 单位为字节，表中除以 1,000,000。沙箱中该工具不能读取 `kern.clockrate`，首次测量统计失败后在允许读取系统性能统计的环境中重跑，表中仅记录成功测量。系统同时有一个 Debug 语料分析进程，未做重复取最优或空载校准；以上为本次实测，不与第 2 节的不同机器、不同版本直接比较。


### 0.94.0 最终核心复核

候选提交 `0ac835b`，相同硬件、编译器和 Release 参数。全部本机构建与真实语料进程结束后，各运行一次 CLI（不导出报告）：

| 设计 | 寄存器 | CDC 路径 | 已同步 / 未同步 | CLI 总耗时 | 峰值 RSS（十进制 MB） |
|---|---:|---:|---:|---:|---:|
| soc_100k | 102,378 | 17,788 | 17,655 / 133 | 0.60 s | 334.74 |
| soc_1m | 1,023,456 | 177,745 | 176,380 / 1,365 | 19.53 s | 2,490.81 |

两项均 0 分析错误、0 告警，退出 3。新增 resolved-net 规范化未改变这些输入的结果。单次实测，不据此推断稳定的性能提升或下降；规模语料不含新的显式多驱动总线。测量开始时另有短暂 DMG 校验读取，未做系统空载校准。日志为 `build/final-bench-soc_100k.log` 与 `build/final-bench-soc_1m.log`。

## 8. OpenCDC 0.96.1 的 macOS 规模与报表复测（2026-12-03）

本机为 Apple M4 Mac（`Mac16,10`）、10 个逻辑 CPU、32 GiB 内存、macOS 15.3.1。两版使用 Apple Clang 17.0.0、CMake 4.0.2 的 arm64 Release 构建，Strict CDC 均为策略 223。基线是 `b4e4329`，候选使用分块写入的 macOS CSV 发布。

下表各格为墙钟耗时（秒）和峰值 RSS（十进制 MB）。仅分析及分析加 CSV 各运行三遍并报告中位数，同时导出 JSON、HTML、CSV 的一栏为单次实测。测量按顺序执行，通过 macOS `/usr/bin/time -l` 采集，每个用例均带 `--require-clean`。数值包含分析、报表写入及进程退出的时间。

| 设计 | 版本 | 仅分析 | 分析 + CSV | 分析 + JSON、HTML、CSV |
|---|---|---|---|---|
| soc_100k | 基线 | 0.78 s / 375.64 MB | 0.79 s / 389.19 MB | 2.49 s / 403.29 MB |
| soc_100k | 分块写入 | 0.81 s / 387.63 MB | 0.79 s / 387.63 MB | 2.50 s / 405.65 MB |
| soc_1m | 基线 | 24.63 s / 2,897.13 MB | 24.77 s / 2,882.16 MB | 33.07 s / 2,879.42 MB |
| soc_1m | 分块写入 | 24.64 s / 2,885.99 MB | 24.78 s / 2,899.59 MB | 33.08 s / 2,882.70 MB |

两版均报告 102,378 / 1,023,456 个寄存器和 17,788 / 177,745 条 CDC 路径。两组用例均为 0 分析错误、0 告警，注入的违规触发严格验收并使 CLI 退出 3。四个 CSV 逐字节一致，排除运行时间字段后 JSON 内容相同。新版百万寄存器用例的 JSON 为 912.89 MB，HTML 为 15.30 MB，路径 CSV 为 77.82 MB。HTML 展示 5,000 条待关注路径，JSON 和 CSV 保留全部路径。

整次运行的峰值包含 HDL 展开和分析图，占用约 2.9 GB。单独计量 177,745 条合成路径的 CSV 发布时，额外峰值 RSS 从 310.08 MB 降至 0.98 MB。测量范围见 [CSV 导出阶段记录](progress/stage-macos-streamed-csv-reports.md)。

```sh
python3 tools/bench/gen_bench.py soc --domains 8 --blocks 1250 --out bench/soc_100k
python3 tools/bench/gen_bench.py soc --domains 8 --blocks 12500 --out bench/soc_1m
/usr/bin/time -l <Release-CLI> analyze bench/soc_1m/bench.ocdc.json --quiet --require-clean
/usr/bin/time -l <Release-CLI> analyze bench/soc_1m/bench.ocdc.json --quiet --require-clean --csv report-csv
/usr/bin/time -l <Release-CLI> analyze bench/soc_1m/bench.ocdc.json --quiet --require-clean \
    --json report.json --html report.html --csv report-csv
```

## 7. 当前 macOS 规模复测与 FIFO 归组优化

macOS 15.3.1 / Apple M4 / 32 GiB，Apple Clang 17 arm64 Release。同一输入、交错三次中位数，CLI `--quiet --require-clean`，不含报告导出：

| 设计 | 基线 fe2919b | FIFO 范围索引 | 峰值 RSS 中位数（基线 / 候选） |
|---|---:|---:|---:|
| soc_100k | 0.77 s | 0.76 s | 375.52 / 359.60 MB |
| soc_1m | 23.88 s | 8.82 s | 2,814.95 / 2,803.96 MB |

百万寄存器用例约减少 63% 耗时；10 万规模基本相当，内存基本相当。两个规模的完整六份 CSV 逐字节一致，100k 的完整 JSON 排除运行时间字段后一致。基准含故意的违例，两版严格退出码均为 3。具体方法、适用范围与回归见 [FIFO 结构范围索引](progress/stage-macos-fifo-structure-index.md)。第 2 节仍保留旧版本和旧机器的历史记录，不应直接跨机器比较。

## 8. macOS 结果视图与取消检查

Apple M4 / 32 GiB / macOS 15.3.1，Apple Clang 17 arm64 Release，原生 Cocoa。每个规模顺序单次运行；不是中位数，也不作为跨版本加速对照。

| 设计 | 首次计算 | 计算及视图填充 | 抓帧完成 | 全过程最大事件循环间隔 | CDC 阶段取消响应 | 全过程峰值 RSS |
|---|---:|---:|---:|---:|---:|---:|
| soc_100k | 0.704 s | 878 ms | 915 ms | 182 ms | 4 ms | 843.83 MB |
| soc_1m | 8.068 s | 8,452 ms | 8,490 ms | 427 ms | 16 ms | 5,338.64 MB |

全过程包括首次分析、成功重分析及取消第三次分析，内存包含保留的分析结果，不能与单次 CLI RSS 直接比较。抓帧时间由启动分析到 window.grab() 完成，包含结果填充，不代表显示器呈现时刻。两规模均验证首次违例与原理图匹配、成功重跑保留另一条所选路径、取消后保留上一份结果。详见 [首次违例原理图定位](progress/stage-macos-initial-violation-schematic.md)。

```sh
<Release-App>/Contents/MacOS/OpenCDC --result-scale-test bench/soc_1m/bench.ocdc.json --screenshot result.png
```

## macOS 复位链源位查询（0.96.1，2026-12-11）

基线 `0c8cfcc`。Apple M4、macOS 15.3.1、AppleClang 17.0.0，Release `-O3 -DNDEBUG`，本项目告警作为错误。每例在无其他构建/回归负载时交错运行基线/候选各三次，以下均为中位数。时间是 Python `perf_counter` 测得的完整 CLI 进程墙钟时间；`/usr/bin/time -l` 记录峰值 RSS 和 peak physical footprint。命令不写 JSON/HTML/CSV，退出码均为 0。

| 生成设计 | 寄存器字 | 物理寄存器位 | 基线 → 候选总时间 | 峰值 RSS | 峰值物理 footprint |
|---|---:|---:|---:|---:|---:|
| 宽复位链：B=1,W=64,000 | 4 | 192,001 | 6.4800 → 0.1675 s | 132.89 → 127.39 MiB | 97.23 → 94.55 MiB |
| 标量对照：B=2,000,W=1 | 8,000 | 8,000 | 0.0487 → 0.0485 s | 43.77 → 43.34 MiB | 21.30 → 20.77 MiB |
| 标量对照：B=8,000,W=1 | 32,000 | 32,000 | 0.1916 → 0.1914 s | 116.42 → 133.75 MiB | 74.92 → 77.31 MiB |

```sh
python3 tools/bench/gen_bench.py reset --blocks 1 --width 64000 --out /tmp/reset-wide
/usr/bin/time -l /path/to/opencdc analyze /tmp/reset-wide/bench.ocdc.json --quiet --require-clean
# 标量对照改为 --blocks 2000/8000 --width 1；默认 --tap 2。
```

生成器使用三拍异步断言/同步释放复位链；第二拍最高位驱动内部寄存器的异步复位。`--tap 1` 是严格退出码 3 的反例，`--tap 2/3` 为退出码 0 的对照。寄存器位数为 `B*(3*W+1)`，不能把宽总线位数称作寄存器字数。

原因是逐位识别时重复扫描整个字的消费者列表。稀疏位区间改用仅在本次复位识别期间存在的区间索引，按原始消费者次序回放；标量、小列表及密集读取保持线性扫描。该数据只代表上述设计，不外推至所有工程。内存包含前端和整个分析流程，RSS 受共享页和运行噪声影响；8,000 个标量链的 footprint 中位数有约 2.4 MiB 增量，不能宣称所有设计内存都下降。

补充无包装平坦 64,000 位 RTL 的三次中位数为 6.5152 → 0.1524 秒，32,000 位为 1.6773 → 0.0950 秒。完整 JSON/CSV 另行执行并与基线核对，不把报告输出混入上述时间。见 [本轮阶段记录](progress/stage-macos-reset-consumer-index.md)。
