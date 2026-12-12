# macOS 工程路径中的嵌入 NUL

## 独立反例

JSON 字符串允许编码 U+0000，而文件系统路径不能把这个字符当作文件名的一部分。旧版接受 crossing.v 后跟 NUL 和 ignored 的路径，最终打开 crossing.v；约束路径、包含目录和 .f 文件中的路径也复现了相同截断。旧版 2cceb62 的五组工程（含正常对照）均严格退出 0。

基线直接从已发布的本地 2cceb62 DMG 提取 CLI。新验收脚本在旧 CLI 的 source/normal 用例观察到返回 0、预期 2，按预期失败。永久反例位于 tests/reference/project-paths，bad.f 是刻意含有原始 NUL 字节的无效清单。

## 修复和范围

策略 282 拒绝原生工程 JSON 中的源路径、源对象 file、约束路径、约束对象 file，以及 includeDirs、waivers、tclSourceDirs、vivadoIpClockConfigs、vivadoClockReports、ipRepositories 路径中的实际 NUL。返回 PRJ-SCHEMA，保留字段上下文、数组索引和 JSON 值的位置。所有这些校验仍在展开任何源文件清单之前完成。

FileList 在规范化清单路径前拒绝路径中的 NUL；读取清单内容后、处理任何条目前，拒绝原始 NUL，并记录该清单的行和列。这样即使无效字节出现在较后行，也不会先打开前面的嵌套清单。覆盖直接源、-f/-F、-v/-y、-I/+incdir、库后缀、宏选项和注释中的原始 NUL。其他语法和宏文本保持原有行为。

反斜杠后跟 u0000 或 000 的普通文本不是实际 NUL，仍能通过这一校验；合法 Unicode 路径不受影响。非路径的 JSON 宏和参数字符串不因本轮路径规则被拒绝。这些规则不改动输入文件，也不把非法路径改写为其前缀。

本轮覆盖原生工程 JSON 和 .f 输入边界，不宣称核对了所有厂商导入、约束解释器及程序内部构造路径的入口。工程和报告格式版本不变，分析规则不变。

## 本地验证

macOS 15.3.1 arm64，Apple Clang 17，Qt 6.10.3，部署目标 14.0。

- 两项新单元测试共 125 条断言，检查全部 JSON 路径种类、对象形式、零依赖读取、Unicode 与转义文本、十种清单上下文、CRLF 行列、父清单预检查及直接 FileList API 的非法清单路径。
- cli.project_paths 覆盖 12 个配置、普通/严格模式共 24 次调用。正常工程两种模式退出 0，非法 JSON 路径或原始 NUL 清单两种模式均退出 2，并包含 NUL 诊断。
- gui.project_file_open 增加非法路径工程，检查 PRJ-SCHEMA、工程位置和行号，保留原工程及上一轮结果，再恢复有效工程。
- 完整 CTest 1,139/1,139 通过，用时 49.76 秒。165 项桌面测试串行运行、峰值一个 OpenCDC，结束后无残留。
- 固定 RGMII、MultiBoot、VHDL 异步 FIFO、混合语言高级 CDC 对照，路径数 30、0、4、16，严格退出 5、5、5、3。除策略版本 280→282 外，工程、展开、RTL、时钟、CDC、诊断、摘要及验收对象一致；每工程四张 CSV 表逐字节一致。

```sh
cmake --build "$BUILD" --config Release --parallel 6
"$BUILD/bin/opencdc_tests" 'Project paths reject embedded NUL*,File lists reject embedded NUL*'
ctest --test-dir "$BUILD" -C Release -R 'cli.project_paths|gui.project_file_open' --output-on-failure
ctest --test-dir "$BUILD" -C Release --parallel 6 --output-on-failure --no-tests=error
"$BUILD/bin/opencdc" analyze tests/reference/project-paths/list.ocdc.json --require-clean
# 退出 2，清单中的 NUL 诊断
```

Desktop 嵌套清单系统读取阻塞仍有未确认根因的边界。本轮使用临时目录的源码/Qt/构建副本，工作区源码位置不变。未改变系统权限，未推送 GitHub，未构建其他平台。完整日志、基线 DMG 提取的 CLI 和反例位于发行工作区 path-validation 目录。
