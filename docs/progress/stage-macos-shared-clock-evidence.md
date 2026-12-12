# macOS 时钟关系依据共享

以 `8d8e0d8` 为基线。时钟关系仍保留发射到捕获方向的判定。旧模型为同一时钟对的两个方向各存一份依据。新版每对时钟有一份默认依据，单向关系或时序例外需要不同文本时保留该方向的覆盖值。设置新的双向依据时清除此前的覆盖值。

定向测试覆盖相同和不同的反向依据、空文本覆盖、两向未核验状态、时钟模型复制和重置。JSON 中的反向关系、两向依据和 Strict CDC 策略 223 继续按同一格式导出。

## 测量方法

使用 Apple M4（`Mac16,10`、32 GiB、macOS 15.3.1），Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 的 arm64 Release 构建。各用例交替执行两版各三次，报告中位数。

单项测试构造 800 或 1,600 个时钟，然后写入每对独立时钟的关系依据并覆盖一个方向。计时覆盖关系矩阵初始化与写入，额外峰值 RSS 是该操作前后的进程峰值之差。端到端测试沿用 [200 和 800 时钟工程](stage-macos-clock-json-relations.md)，通过 `/usr/bin/time -l` 测量分析和命令行退出。

```sh
/usr/bin/time -l opencdc analyze clocks-800/project.ocdc.json --quiet --require-clean
opencdc analyze clocks-800/project.ocdc.json --quiet --require-clean --json result.json
```

| 用例 | 基线耗时 / 峰值 RSS | 新版耗时 / 峰值 RSS |
|---|---:|---:|
| 200 时钟工程 | 0.02 s / 33.29 MB | 0.02 s / 29.54 MB |
| 800 时钟工程 | 0.24 s / 356.37 MB | 0.22 s / 297.53 MB |
| 800 时钟关系模型 | 49.70 ms / 109.71 MB 额外 | 42.61 ms / 55.23 MB 额外 |
| 1,600 时钟关系模型 | 205.18 ms / 438.58 MB 额外 | 165.82 ms / 220.69 MB 额外 |

两种工程的报告在归一化开始时间、总耗时和阶段耗时后 SHA-256 相同。800 时钟用例保留 319,600 对关系和 319,601 条诊断。

## 固定 HDL 语料

读取仓库现有 SystemVerilog 和 VHDL 语料脚本列出的 109 个本地锁定配置，再加上 Cam2DVI 整板网表。两版对每个配置使用相同的顶层、源码、约束和 FuseSoC 目标，逐项比对 CLI 退出码、完整 JSON 及建议 SDC。除归一化运行时间外，110 个结果逐项相同，诊断次序也一致。Chiplab、NES MiSTer 和 Cam2DVI 分别报告 138、743 和 243 条 CDC 路径。语料中的原有诊断和严格验收阻断仍在对应工程中体现。

## 本机回归与交付

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

直接运行 `opencdc_tests '[clock],[sdc-suggest]'` 通过 56 个测试用例，完整 CTest 通过 1,010 项。DMG、代码签名和 SHA-256 校验通过。包内 CLI 与桌面主程序均为 arm64，最低部署目标为 macOS 15.0。只读挂载后，包内 CLI 的 800 时钟工程 JSON 与基线一致（归一化运行时间），Cocoa 应用通过 800 时钟关系矩阵、方向依据、结果重置和同一工程的后台报表导出。

DMG 的 SHA-256 为 `87b8081ab8edda50e246042c7bc4d990ac8348d39b64f0b88bea2a4f65f07db5`。
