# Strict CDC 复核 Verilog 文件清单选项

严格验收策略 268 增加 `ignored-file-list-options`。`.f` 中未求值的选项逐项生成 `PRJ-FILELIST-OPTION`，附清单路径、行和列。普通分析继续使用已读取的设计。桌面报告的阻断项筛选到对应 Messages，选中诊断可打开清单原文。HTML 和 JSON 一并保留每条诊断。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 配置启用编译警告即错误。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --file-list-refresh-test
```

- 使用只需单时钟的工程复现。普通分析完成，旧版严格检查忽略 `-y`、`-v` 和 `+libext+` 后通过。新版按同一组选项的三个诊断阻断严格验收，退出码为 5。原分析路径与时钟结果一致。
- 定向回归核对了 Messages 过滤和双击打开清单，覆盖嵌套清单路径中的空格。CLI 用例覆盖 7 个选项，核对摘要预览以外的诊断也有源位置。
- MultiBoot 对照保留原工程分析、诊断和严格验收阻断项，策略版本由 267 更新为 268。
- 6 路并发全量回归通过 1,109 项，用时 43.70 秒。161 项桌面用例逐个执行，进程采样峰值为 1，测试结束后无残留进程。
