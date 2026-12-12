# macOS 分析诊断收集

以 `f8be2a9` 为基线。前端、约束读取、时钟分析、Vivado 时钟对照和 CDC 分析将诊断按产生顺序直接写入会话的结果缓冲。每组诊断在原有阶段完成点提交。取消分析时，回滚到该组的写入起点，已提交的阶段诊断和导入说明仍可访问。

定向回归让测试前端写出诊断后主动取消分析，检查结果只包含此前的导入说明。回滚会销毁未完成阶段的诊断条目，缓冲的预留容量随取消结果释放。桌面显示上一份已完成的结果。

## 规模测试

在 Apple M4（`Mac16,10`、32 GiB、macOS 15.3.1）上运行 arm64 Release 构建，使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3，启用 `OPENCDC_WARNINGS_AS_ERRORS`。预热后交替执行基线和本次构建各三次，报告中位数。峰值 RSS 使用十进制 MB。

```sh
/usr/bin/time -l opencdc analyze clocks-800/project.ocdc.json --quiet --require-clean
opencdc analyze clocks-800/project.ocdc.json --quiet --require-clean --json result.json
```

| 工程 | 基线耗时 / 峰值 RSS | 新版耗时 / 峰值 RSS |
|---|---:|---:|
| 200 时钟 | 0.02 s / 33.06 MB | 0.02 s / 27.16 MB |
| 800 时钟 | 0.22 s / 297.29 MB | 0.20 s / 247.23 MB |

800 时钟工程的峰值 RSS 下降 50.05 MB（16.8%）。基准覆盖 CLI 分析至退出，JSON 导出另外核对。排除开始时间、总耗时和阶段耗时后，两种规模的完整 JSON 与基线逐字节一致。800 时钟工程保留 319,600 对时钟关系和 319,601 条诊断。两种规模的既有 Strict CDC 阻断均返回退出码 5，策略版本为 223。工程生成方法见 [多时钟 JSON 导出阶段记录](stage-macos-clock-json-relations.md)。

## 固定 HDL 语料

对照 `tools/ci/sv-corpus.sh` 和 `tools/ci/vhdl-corpus.sh` 列出的 109 个本地锁定配置，以及 Cam2DVI 整板网表。两版都向 CLI 传入相同工程和目标，并启用 `--quiet --require-clean --json … --suggest-sdc …`。110 个配置的退出码、完整 JSON（排除运行时间字段）及建议 SDC 一致，诊断顺序也一致。Chiplab、NES MiSTer 和 Cam2DVI 分别报告 138、743 和 243 条 CDC 路径。

## 本机回归与交付

```sh
cmake --build build --config Release --parallel 4
build/bin/opencdc_tests '[session]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
codesign --verify --deep --strict /path/to/OpenCDC.app
shasum -a 256 -c SHA256SUMS
```

定向回归通过 9 个用例、145 条断言，完整 CTest 通过 1,010 项。DMG 完整性、应用签名和 SHA-256 校验通过。CLI 和桌面主程序均为 arm64，最低部署目标为 macOS 15.0。

只读挂载 DMG 后，包内 CLI 和 Cocoa 应用在同一组严格验收用例中分别通过安全用例和拦截一个违规路径的用例。CLI 对 200 时钟工程导出的 JSON 与归一化基线相同。包内桌面应用通过 800 时钟关系矩阵与结果重置测试，以及 200 时钟工程的后台报表导出、输入保护和关闭等待测试。

DMG 的 SHA-256 为 `de45bdc85a0147f685709386610a791da72bd55ceb901711b0c33c20d12cecdc`。
