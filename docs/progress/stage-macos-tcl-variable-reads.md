# macOS Tcl 未定义变量读取

以本地提交 `fc9ebd7` 和 Strict CDC 策略 223 为基线。约束解释器曾把 `[set bypass]` 读取未定义变量的结果当作空字符串。带 `if {[set bypass] eq ""}` 的缩减工程因此执行了时钟互斥声明，把一条实际跨域路径排除在报告外，Strict CDC 返回 0。macOS 自带的 Tcl 8.5.9 对同一变量读取返回错误，显式将变量设为空值后才执行分支。[Tcl set 命令参考](https://www.tcl-lang.org/man/tcl8.6/TclCmd/set.htm)

策略 224 对未定义的 `set` 读取、`$var` 替换和表达式读取产生带文件及行号的 `CON-PARSE` 错误。依赖该值的条件、计算出的变量名和约束选择器沿用未解析值处理。一次命令替换中的后续命令也无法为失败的读取提供结果。独立约束继续用于尽可能完整的分析。显式空值、已定义变量、以及 Tcl 短路跳过的读取按原语义处理。

## 定向结果

用两个主时钟驱动发射与捕获寄存器，输入延迟归属于发射时钟。以下结果均来自 `--require-clean`。错误位置为用例约束第 4 行。

| 约束 | 基线退出码 / 时钟关系 / 跨域路径 | 新版退出码 / 时钟关系 / 跨域路径 |
|---|---|---|
| 条件中读取未定义的 `[set bypass]` | 0 / 互斥 / 0 | 1 / 未知 / 1 |
| 条件中读取未定义的 `"$bypass"` | 5 / 互斥 / 0 | 1 / 未知 / 1 |
| 将 `bypass` 定义为空值后执行条件 | 0 / 互斥 / 0 | 0 / 互斥 / 0 |
| 基础时钟约束，未声明互斥 | 5 / 未知 / 1 | 5 / 未知 / 1 |

新版在两个失败条件下均保留 `top.launch → top.q`。CLI 集成测试还验证未定义延迟数值无法覆盖此前有效的输入延迟，跨域的发射时钟仍为 A。JSON 和 HTML 记录 `analysis-errors` 阻断项及错误来源。

## 固定 HDL 语料

对照 SystemVerilog 和 VHDL 回归脚本中的 109 个本地锁定配置，以及 Cam2DVI 整板网表。两版执行相同工程的 `analyze --quiet --require-clean --json … --suggest-sdc …`。排除运行时间字段和验收策略版本后，110 个配置的完整 JSON、诊断顺序、建议 SDC 和 CLI 退出码全部一致。

## 本机回归

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 4
build/bin/opencdc_tests '[constraints]'
opencdc analyze missing.ocdc.json --require-clean --quiet --json result.json --html result.html
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

约束定向测试通过 112 个用例及 1,696 条断言，覆盖空值、短路、命令替换、计算出的变量名和选择器。首次完整回归里的静默端点用例仍以旧的退出码为预期。更新该用例后，普通和严格分析均核对错误退出、原始变量诊断和零条生效例外。完整 CTest 通过 1,012 项。

## macOS 安装包

DMG 的完整性、应用签名和 SHA-256 校验均通过，CLI 和桌面主程序均为 arm64，最低部署目标为 macOS 15.0。只读挂载后，CLI 与 Cocoa 应用都在两种未定义变量用例中阻断验收，并接受显式空值用例。包内还验证了普通安全与违规工程、800 时钟矩阵，以及后台报表导出和输入保护。

DMG 的 SHA-256 为 `b02ebc8572f58f51d1d8488cdab247d93ffb0765f5513158b5e5a824f04beea0`。
