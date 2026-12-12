# macOS 大型 HTML 报告导出

以 `4ca0f94` 为基线。原 HTML 导出会在内存生成整份报告，再交给文件写入器。新版的 CLI 和 macOS 桌面将同一渲染器直接连接到暂存文件，暂存文件的写入流以 64 KiB 缓冲合并短写入。关系矩阵生成时同时统计未知关系对数，未知关系表随后按原顺序逐行写出。诊断、关系、约束建议、Strict CDC 策略 223 及路径预览规则保持原有格式。

新增回归核对双向未知、仅反向未知、名称及依据转义、超出缓冲大小的诊断和尾部落盘。另通过 `RLIMIT_FSIZE` 限制临时子进程只可写入 65,543 字节，复现实际文件写入失败。CLI 返回 2，原报告字节保持一致，暂存文件已清理。

CLI 正常写入命名管道及硬链接的测试均通过。读出的 HTML 归一化运行时间后与基线一致，硬链接的两个路径仍指向同一个 inode。

## 基准结果

设备为 Apple M4（`Mac16,10`、32 GiB、macOS 15.3.1）。两版均使用 Apple Clang 17.0.0 和 CMake 4.0.2 的 arm64 Release 构建，桌面使用 Qt 6.8.3。各规模交替运行两版各三次并报告中位数。端到端峰值包括分析模型和报告写入，`/usr/bin/time -l` 的字节数以十进制 MB 表示。

| 用例 | 基线耗时 / 峰值 RSS | 新版耗时 / 峰值 RSS |
|---|---:|---:|
| 200 时钟，分析和 HTML | 0.08 s / 104.05 MB | 0.07 s / 37.93 MB |
| 800 时钟，分析和 HTML | 1.31 s / 1,433.76 MB | 1.13 s / 398.90 MB |
| 100k 寄存器，分析和 HTML | 0.83 s / 385.58 MB | 0.83 s / 406.45 MB |
| 800 时钟，单独计量 HTML | 1.023 s / 619.50 MB 额外 | 0.824 s / 0.33 MB 额外 |

单独计量时，先构建 800 个时钟、319,600 对关系和 319,600 条合成诊断。分别链接两版分析引擎，使用同一二进制文件流写出 HTML，统计开始前与关闭文件后进程峰值 RSS 的增量。两份 183,069,815 字节的报告逐字节一致。

端到端的多时钟工程沿用 [200 和 800 时钟生成方式](stage-macos-clock-json-relations.md)，100k 寄存器工程沿用 [规模基准](../benchmarks.md) 第 8 节。读取两版 HTML 时，仅归一化头部时间戳和耗时及阶段耗时，计算得到相同 SHA-256。800 时钟报告为 291,239,923 字节，含 640,000 个矩阵单元格、319,601 条诊断及建议约束。100k 报告含原有的 5,000 项待关注路径明细。另运行一轮 `cdc_advanced`，确认 16 条路径、16 幅 SVG 及完整报告与基线一致。

```sh
/usr/bin/time -l opencdc analyze clocks-800/project.ocdc.json --quiet --require-clean --html clocks-800.html > /dev/null
/usr/bin/time -l opencdc analyze bench/soc_100k/bench.ocdc.json --quiet --require-clean --html soc-100k.html > /dev/null
```

## 本机回归与交付

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

完整 CTest 通过 1,007 项。DMG 完整性、应用签名和 SHA-256 校验通过。包内 CLI 和桌面主程序均为 arm64，最低部署目标为 macOS 15.0。

只读挂载后，包内 CLI 的 800 时钟工程 HTML 排除运行时间字段后与基线一致。包内 Cocoa 应用通过同一工程的 HTML 后台导出、输入保护与关闭等待检查，也通过 JSON 菜单导出及两种严格模式样例。

DMG 的 SHA-256 为 `a498d138a3ab2626bcc6b0c863f58cbc62e9117d002afe6ae8ba8cb261a8db43`。
