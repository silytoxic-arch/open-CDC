# macOS Tcl source 约束载入

以本地提交 `9d4f9f4` 和 Strict CDC 策略 224 为基线。旧版 `source` 把最后一个实参作为文件名，跳过此前的实参和声明的编码。它因此执行了带有多余实参、未知编码名或无效 UTF-8 的约束文件，并曾把 Shift-JIS 文本按其他编码读入。四个缩减用例均错误执行了互斥声明并通过 Strict CDC。macOS 自带的 Tcl 8.5.9 对参数错误及未知编码报错，并按声明的 Shift-JIS 正确执行两种条件。[Tcl source 命令参考](https://www.tcl-lang.org/man/tcl8.6/TclCmd/source.htm)

策略 225 校验单一文件实参和可选编码。显式 UTF-8 使用严格验证，macOS 的其他显式编码使用系统 Tcl 编码表，再转成标准 UTF-8。约束脚本仍由 OpenCDC 的解释器执行，Tcl 库负责字节转换。没有指定编码的文件沿用项目的自动识别方式。载入按 Tcl 处理换行及文件结束标记，并保留 Vivado 的 `-notrace` 前缀和现有文件搜索顺序。

非法参数产生 `CON-PARSE`，无法解码产生 `CON-SOURCE-ENCODING`。诊断指向调用方的 `source` 行，解码错误附被读文件路径。一次命令替换内的后续命令无法掩盖该次载入失败。被读取但解码失败的约束文件也受导出覆盖保护。

## 构建与定向复现

以两个主时钟分别驱动发射与捕获寄存器，输入延迟绑定到发射时钟。把互斥声明放进被载入的文件。Shift-JIS 用例由 UTF-8 主脚本提供待比较的日文，以验证实际选择的分支。

```sh
cmake --build build --config Release --parallel 4
build/bin/opencdc_tests '[constraints]'
opencdc analyze encoded.ocdc.json --require-clean --quiet --json result.json --html result.html
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

在 Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 上构建 arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

| 工程中的载入命令 | 基线退出码 / 跨域路径 | 新版退出码 / 跨域路径 |
|---|---:|---:|
| 多余的文件实参 | 0 / 0 | 1 / 1 |
| 未知编码名 | 0 / 0 | 1 / 1 |
| 显式 UTF-8 中的无效字节 | 0 / 0 | 1 / 1 |
| Shift-JIS，正确比较后跳过互斥 | 0 / 0 | 5 / 1 |
| Shift-JIS，正确比较后执行互斥 | 5 / 1 | 0 / 0 |
| 普通单文件载入 | 0 / 0 | 0 / 0 |

新版错误均指向调用脚本第 4 行，受影响的跨域路径为 `top.launch → top.q`。将报告输出路径设为解码失败的约束文件时，CLI 返回 2，原始文件逐字节保留。

约束定向回归通过 114 个用例和 1,714 条断言。覆盖显式 UTF-8 的 BOM、CRLF 续行、单独的 CR、Tcl 文件结束标记、跨转换缓冲区的 Shift-JIS，以及包含补充平面字符的 `unicode` 文件。

## 固定 HDL 语料

对照现有 SystemVerilog 和 VHDL 脚本列出的 109 个本地锁定配置，以及 Cam2DVI 整板网表。两版按相同工程和目标执行 `analyze --quiet --require-clean --json … --suggest-sdc …`。排除运行时间和验收策略版本后，110 个配置的 CLI 退出码、完整 JSON、诊断顺序和建议 SDC 均一致。

## 本机回归与安装包

完整 CTest 通过 1,014 项。DMG 验证镜像完整性、应用签名和 SHA-256。CLI 和桌面主程序均为 arm64，最低部署目标为 macOS 15.0。只读挂载后，包内 CLI 的 JSON、HTML 结果与 Cocoa 界面同时验证上述六个导入用例。包内还通过 800 时钟矩阵、后台报表导出和输入保护测试。

DMG 的 SHA-256 为 `3cbc28e909cf181226f8b0fb75bd52ad9bfa14bb42a3c008997eb003c9bd1104`。
