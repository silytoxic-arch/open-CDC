# macOS Tcl 未解析命令的约束传播

以本地提交 `f884c32` 和 Strict CDC 策略 227 为基线。旧版在通用词语替换中会把未识别的 `[array names vendor_cache]` 当作普通文本。后续 `foreach` 把命令自身拆为迭代项，执行了本应依赖数组内容的时钟互斥约束。另一方面，在表达式中调用未知命令曾返回空值，也可能错误触发条件。Tcl 对命令替换执行括号内的脚本，只有成功执行的最后一条命令才能提供结果。[Tcl 命令替换文档](https://www.tcl-lang.org/man/tcl8.6/TclCmd/Tcl.htm)

策略 228 将含参数的明确命令形式及独立的命令标识符与 HDL 位索引区分开来。无法执行的命令替换产生 `CON-TCL-DEFERRED-COMMAND`，让依赖它的时钟声明、条件和循环保持待核验状态。失败的替换结束其脚本序列，防止随后执行的命令覆盖失败结果。明确的 HDL 位选和花括号内的字面值保留原行为。数组操作仍属于未建模的 Tcl 功能。

## 缩减工程

在两个分别驱动发射与捕获寄存器的主时钟之间放置一条跨域路径。测试用 Tcl 条件或循环决定是否向工程声明互斥。使用本机 Tcl 独立核验，从空数组取出元素名不会执行循环，失败的命令也不会执行后续赋值。

| 约束情形 | 基线退出码 / 跨域路径 | 新版退出码 / 跨域路径 |
|---|---:|---:|
| `foreach` 使用未建模数组查询结果 | 0 / 0 | 1 / 1 |
| 条件把未知命令结果与空字符串比较 | 5 / 0 | 5 / 1 |
| 命令替换在失败之后包含赋值 | 5 / 0 | 5 / 1 |
| 独立的未知无参命令用作循环输入 | 0 / 0 | 1 / 1 |
| 正常定义并执行的过程 | 0 / 0 | 0 / 0 |

四个阻断用例均保留 `top.launch → top.q`，时钟关系为未知。两条退出码为 1 的用例还报告随后读取的变量没有定义，因为此前的赋值依赖失败的命令。CLI 定向回归还覆盖带 `-quiet` 的时钟分组命令，以及诊断在 JSON 与 HTML 中的可追踪性。

## 原始 MiSTVGA DDR 约束

沿用提交 `6de2899da398524183b22484d996498793a50589` 的 Arria V GX 工程验证副本，顶层 `a5gx_mistvga_top`，追加原始 DDR SDC。第 158 行现在明确报告 `array names` 未建模。诊断总数从 1,027 降到 162。其中位于该 SDC 第 158 行及之后的诊断从 848 降到 6。被错误进入的循环少记录 10 条忽略的 `set_multicycle_path`，时钟、时钟关系及完整 CDC 路径内容一致，均为 329 条路径。缺失的辅助脚本和未建模的工具流程仍阻断严格检查。[MiSTVGA 原始 DDR 约束](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/ip/ssram/memory/synthesis/submodules/memory_mem_if_ddr3_emif_0_p0.sdc)

## 固定 HDL 语料

对照 SV 和 VHDL 回归脚本的 109 个锁定配置，加上 Cam2DVI 整板网表。逐项运行相同工程和目标的 `analyze --quiet --require-clean --json … --suggest-sdc …`。排除运行时间和策略版本后，110 个配置的 CLI 退出码、完整 JSON、诊断顺序和建议 SDC 均一致。

## 本机回归

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 4
build/bin/opencdc_tests '[constraints]'
opencdc analyze array.ocdc.json --quiet --require-clean --json result.json --html result.html
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

约束定向回归通过 119 个用例及 1,739 条断言。完整 CTest 通过 1,019 项。DMG 通过镜像完整性、应用签名和 SHA-256 校验，CLI 和桌面主程序均为 arm64，最低部署目标为 macOS 15.0。

只读挂载 DMG 后，在包内 CLI、JSON、HTML 和 Cocoa 应用中核对了五个缩减用例。此外，包内通过 800 时钟关系矩阵和后台报表导出测试。

DMG 的 SHA-256 为 `871f11a4411f658461c3f09754259a01f68feb5dc644cbf64ccaa7bd8191c807`。
