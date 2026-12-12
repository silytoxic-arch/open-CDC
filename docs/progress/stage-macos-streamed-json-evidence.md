# macOS 大型 JSON 报告导出

基线为 `1c8e855`。JSON 过去已逐条写出寄存器和 CDC 路径，实例树和同步器结构仍先建立整块 JSON 对象。现在逐个写出同步器结构，并按层次顺序写出每个实例及其子实例。输出按 64 KiB 缓冲合并，单段大于缓冲容量时直接写入。CLI 和桌面后台导出共用写入函数，沿用结果格式 2 和 Strict CDC 策略 223。

现有分析测试继续核对层次、路径、寄存器时钟和时序约束。新增用例覆盖紧凑格式、0/2/4 空格缩进、多个顶层、嵌套实例、空子列表、含引号和换行的字段、无效 UTF-8 替换及超过缓冲大小的字段。

## 单独计量 JSON 导出

在 Apple M4 上预先构建 200,001 个实例和 100,000 个同步器结构，再单独测量向普通文件写出 JSON。合成数据含一个顶层、20,000 个子实例、每个子实例下的九个叶实例和五个同步器结构。用 Apple Clang 17.0.0、C++20 arm64 Release 编译测量程序，分别链接两版的分析引擎并调用 `writeJson`。两版各运行三次并交替先后顺序。内存列是开始写出前与关闭文件后通过 `getrusage(RUSAGE_SELF)` 取得的进程峰值 RSS 之差的中位数。

| 实现 | 额外峰值 RSS | 写出耗时中位数 |
|---|---:|---:|
| `1c8e855` | 531.71 MB | 1.059 s |
| 流式层次和结构 | 0.80 MB | 0.976 s |

两份 149,798,514 字节的 JSON 经 `cmp` 确认逐字节一致。该实验只计量实例树和同步器结构的导出开销。除导出暂存外，完整分析还持有展开模型和 CDC 依赖图。

## 完整分析与 JSON 导出

使用 [规模基准](../benchmarks.md) 第 8 节的 `soc_100k` 和 `soc_1m` 输入。两版使用同一台 Apple M4 Mac（`Mac16,10`、32 GiB，macOS 15.3.1），Apple Clang 17.0.0 和 CMake 4.0.2 的 arm64 Release 构建。每组交替执行三次，报告墙钟时间和峰值 RSS 中位数。CLI 以退出 3 报告故意植入的未同步跨域。

```sh
/usr/bin/time -l <Release-CLI> analyze bench/soc_100k/bench.ocdc.json --quiet --require-clean --json report-100k.json
/usr/bin/time -l <Release-CLI> analyze bench/soc_1m/bench.ocdc.json --quiet --require-clean --json report-1m.json
```

| 设计 | 寄存器 | CDC 路径 | 基线耗时 / 峰值 RSS | 新版耗时 / 峰值 RSS |
|---|---:|---:|---:|---:|
| `soc_100k` | 102,378 | 17,788 | 2.40 s / 383.78 MB | 2.04 s / 410.08 MB |
| `soc_1m` | 1,023,456 | 177,745 | 34.56 s / 2,866.23 MB | 31.42 s / 2,887.60 MB |

两版报告的同步器结构数分别为 16,962 和 169,541，均为 0 分析错误和 0 告警。全程峰值 RSS 包含 HDL 展开、时钟域和 CDC 分析，百万工程约占 2.9 GB。

两种规模的报告在排除 `elapsedSeconds`、`startedAtUtc` 和阶段的 `seconds` 字段后 SHA-256 一致。新版报告分别为 167,538,492 和 912,889,285 字节。

## 本机构建和 DMG 验证

构建启用 `OPENCDC_BUILD_GUI`，使用 Qt 6.8.3。测试和包暂存在本机 RAM 卷。主命令如下。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

全量 CTest 通过 1,005 项。DMG 完整性和应用签名验证通过。镜像内的 CLI 和桌面应用主程序为 arm64，最低部署目标为 macOS 15.0。只读挂载后，包内 CLI 导出的 100k 工程 JSON 排除运行时间字段后与基线一致。Cocoa 应用通过正常通过和违规拦截两种严格模式用例，并通过后台报表导出、输入保护和关闭等待检查。

本阶段在 macOS 15.3.1 上验证。DMG 的 SHA-256 为 `f513ce2cce3dd10a684b5b525e9e2431c5d41816f06c2d36a3bd9b7a9ff6a09c`。
