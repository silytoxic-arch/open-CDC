# macOS Tcl 命令替换错误传播

以本地提交 `aa8b31b` 和 Strict CDC 策略 229 为基线。部分带 `CON-PARSE` 的 Tcl 命令仍返回空结果，从而触发比较空字符串的分支。嵌套脚本也可能继续执行，用后续赋值覆盖失败结果。两个时钟之间的一条真实跨域路径可因此被错误声明为互斥并从模型中消失，即使旧版已因原始诊断阻断严格检查。

策略 230 在命令替换内传播 `CON-PARSE`，报告原始错误和源位置，并结束失败的内层脚本。表达式中的实际替换失败会停止后续求值，过程参数替换失败会跳过过程体。合法空值和逻辑短路按 Tcl 规则处理。[Tcl 语法参考](https://www.tcl-lang.org/man/tcl8.6/TclCmd/Tcl.htm)

## 定向对照

缩减工程中，时钟 A 和 B 分别驱动发射和捕获寄存器。本机 Tcl 8.5.9 使用 `catch` 对照同一组 Tcl 输入。六个异常用例均返回错误，互斥声明调用次数为 0。三个合法对照均执行一次声明。

| 约束情形 | 基线退出码 / 跨域路径 | 新版退出码 / 跨域路径 |
|---|---:|---:|
| 参数过多的 `set` 用于空字符串比较 | 1 / 0 | 1 / 1 |
| 错误的 `set` 后接另一条赋值 | 1 / 0 | 1 / 1 |
| 内层 `if` 除零后接赋值 | 5 / 0 | 5 / 1 |
| 原始 Digilent 过程调用缺少参数 | 1 / 0 | 1 / 1 |
| 过程参数替换失败，过程体使用独立的常量声明 | 1 / 0 | 1 / 1 |
| 比较左操作数失败，右操作数包含互斥命令 | 1 / 0 | 1 / 1 |
| Digilent 过程正常调用、合法空值和逻辑短路 | 0 / 0 | 0 / 0 |

六个异常用例均报告原始 `CON-PARSE`，并保留 `top.launch → top.q` 及未知时钟关系。附加的对象查询回归核对了正则或过滤表达式无效时的赋值中止，以及合法零匹配时的空集合。

## 原始约束与真实工程

Digilent 用例使用 MIT 许可项目固定提交 `0362ce72d39eebc400fdabacff706ee7fa8ad564` 的原始 `dvi2rgb_v1_3.tcl` 及关联 `dvi2rgb_v1_0.gtcl`。测试约束分别以正常和缺参两种方式调用 `gen_USERPARAMETER_kEdidFileName_ENABLEMENT`。[Digilent 原始脚本](https://github.com/Digilent/vivado-library/blob/0362ce72d39eebc400fdabacff706ee7fa8ad564/ip/dvi2rgb/xgui/dvi2rgb_v1_3.tcl)

包含原始 DDR SDC 的 MiSTVGA 扩展工程固定在 `6de2899da398524183b22484d996498793a50589`，顶层 `a5gx_mistvga_top`。完整 CDC 结果、时钟分析和退出码 1 一致，共 329 条跨域路径。诊断从 162 条降到 149 条。第 43 和 709 行保留未定义变量诊断，原有的后续表达式错误分别改为 `CON-TCL-DEFERRED-CONDITION`，另有 13 条后续诊断因失败后停止求值而消失。辅助脚本缺失与工具专用命令仍是该工程的覆盖缺口。[MiSTVGA 原始 DDR 约束](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/ip/ssram/memory/synthesis/submodules/memory_mem_if_ddr3_emif_0_p0.sdc)

另用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 SV 和 VHDL 回归脚本中的 109 个固定配置及 Cam2DVI 整板网表。排除运行时间和策略版本后，110 个配置的 CLI 退出码、完整 JSON、诊断顺序和建议 SDC 均一致。

## 本机回归

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。使用 arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 4
build/bin/opencdc_tests '[constraints]'
opencdc analyze arity.ocdc.json --quiet --require-clean --json result.json --html result.html
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向回归通过 122 个用例及 1,753 条断言。完整 CTest 通过 1,022 项，用时 33.01 秒。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，在包内 CLI、JSON、HTML 和 Cocoa 桌面应用中核对九个定向用例，并通过 200 时钟 JSON 对照、800 时钟矩阵及后台报表导出测试。镜像完整性、应用 ad hoc 签名和 SHA-256 均通过校验。包内两个主程序均为 arm64，最低部署目标为 macOS 15.0。

DMG 的 SHA-256 为 `b3c568b9075788f71421c8974eab9672c3a6ebe25da30962ebe102b6766989ba`。
