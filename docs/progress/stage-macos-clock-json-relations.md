# macOS 多时钟工程 JSON 导出

以 `9fc72b3` 为基线。导出时，旧版先构建所有时钟关系和诊断的 JSON 对象，再序列化这些集合。800 个独立时钟产生 319,600 对关系，工程也为每对时钟生成一条未知关系诊断。新版逐个写出时钟、时钟对和诊断，并复用单条关系及诊断的字段缓冲。JSON 格式仍为 2，Strict CDC 策略为 223。

回归核对时钟索引顺序、关系和依据。当两向关系或依据不同时，保留反向字段。测试覆盖同一关系的两向依据不同、对称关系紧接两向不同的关系、单时钟的空关系数组、无时钟的 `null`、诊断位置和多行 Unicode 备注。桌面 File 菜单自测还核对了导出报告中的时钟数、关系数和诊断数。

## 测量方法

设备为 Apple M4（`Mac16,10`、32 GiB、macOS 15.3.1）。两版均使用 Apple Clang 17.0.0 和 CMake 4.0.2 的 arm64 Release 构建。桌面部分使用 Qt 6.8.3。各组交替运行两版各三次，报告中位数。

- 单独计量导出时，先构建 800 个时钟的结果，按每对时钟构造一条诊断，并设置一条单向关系。分别链接两个版本的引擎，调用 `writeJson` 写普通文件。额外峰值 RSS 取开始写入前与关闭文件后 `getrusage(RUSAGE_SELF)` 返回值的差。
- 端到端工程按 [800 时钟矩阵工程](stage-macos-lazy-clock-relations.md) 的结构生成。200 和 800 时钟的样例分别为每个独立顶层时钟建立一个寄存器实例，并在 SDC 逐一创建同周期的时钟。运行 CLI 严格检查和 JSON 导出，按 `/usr/bin/time -l` 记录进程墙钟时间和峰值 RSS。

```sh
/usr/bin/time -l opencdc analyze clocks-800/project.ocdc.json --quiet --require-clean --json clocks-800.json > /dev/null
```

## 对照结果

| 用例 | 时钟对 | 基线耗时 / 峰值 RSS | 新版耗时 / 峰值 RSS |
|---|---:|---:|---:|
| 200 时钟，分析和导出 | 19,900 | 0.11 s / 83.38 MB | 0.08 s / 37.27 MB |
| 800 时钟，分析和导出 | 319,600 | 1.74 s / 1,045.15 MB | 1.21 s / 356.71 MB |
| 800 时钟，单独计量导出 | 319,600 | 1.295 s / 604.88 MB 额外 | 0.791 s / 0.59 MB 额外 |

单独计量导出生成的 137,802,328 字节 JSON 与基线逐字节一致。两组工程的完整报告在排除 `elapsedSeconds`、`startedAtUtc` 和阶段的 `seconds` 后分别计算 SHA-256，结果各自与基线一致。新版的 800 时钟报告为 201,493,000 字节。

两种规模均有与时钟对等量的 `CLK-RELATION-UNKNOWN`，以及 1 条 `CDC-NO-DOMAIN`。所有时钟对均按原顺序导出并保留依据，0 分析错误、0 告警。严格检查因存在未知时钟关系等覆盖问题而退出 5。进程峰值包括分析结果仍在内存中的时钟关系和诊断，单独计量只反映序列化的额外开销。

## 本机回归与交付

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

完整 CTest 通过 1,006 项。镜像完整性、应用签名和 SHA-256 校验通过。包内 CLI 和桌面主程序均为 arm64，最低部署目标为 macOS 15.0。

只读挂载后，包内 CLI 对 800 时钟工程的导出排除运行时间字段后与基线一致。包内 Cocoa 应用通过同一工程的 File 菜单后台 JSON 导出，核对全部 319,600 对关系、319,601 条诊断和 Strict CDC 结论。后台自测还验证了原报告替换、工程输入保护、关闭等待及其他报表导出。包内两个严格模式样例分别通过验收和拦截检查。

DMG 的 SHA-256 为 `9619785e9e1248e47be0da7d8fe0cfe3abacabefc468afcdd835487d8f5f7b1c`。
