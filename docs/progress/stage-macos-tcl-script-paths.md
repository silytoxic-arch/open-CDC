# macOS Tcl 脚本路径查询

以本地提交 `4dbd2f0` 和 Strict CDC 策略 225 为基线。通过 `[file dirname [info script]]` 和 `[file join …]` 生成的载入路径曾被当作普通文本。使用该写法载入时钟约束的缩减工程因此丢失了声明，报告一个未知关系和一条待审查跨域。新版解析实际路径，载入文件，并在关系依据中保留子约束文件的行号。

策略 226 支持 `info script` 和 `file dirname`、`file join`、`file normalize`、`file tail`。活动脚本路径取自约束载入栈。调用跨文件定义的过程时，脚本路径指向当前活动文件，诊断仍可使用过程定义的位置。相对的 `file normalize` 以活动约束文件的目录为基准，让 CLI 和桌面得到同一路径。macOS 的四个文件查询使用系统 Tcl 的路径规则。OpenCDC 将命令和实参作为固定操作及文字值传递，脚本继续由内部约束解析器执行。[Tcl info](https://www.tcl-lang.org/man/tcl8.6/TclCmd/info.htm) · [Tcl file](https://www.tcl-lang.org/man/tcl8.6/TclCmd/file.htm)

其他 `file` 和 `info` 子命令会报告未解析的约束值。依赖这些值的分支和选择器暂缓应用。定向测试验证了写入类文件命令的保护、空格和多字节目录名、跨文件过程、嵌套载入、路径绝对分量与错误实参。

## 缩减工程与原始脚本

| 用例 | 基线退出码 / 跨域路径 | 新版退出码 / 跨域路径 |
|---|---:|---:|
| 从含空格的路径载入互斥时钟约束 | 5 / 1 | 0 / 0 |
| 调用 Digilent 原始 Tcl 生成辅助文件中的过程 | 5 / 1 | 0 / 0 |
| 条件依赖尚未实现的 `file exists` | 5 / 0 | 5 / 1 |

Digilent `vivado-library` 固定在 `0362ce72d39eebc400fdabacff706ee7fa8ad564`，MIT 许可。缩减工程载入未改动的 `dvi2rgb_v1_3.tcl`。该文件计算路径并载入原始 `dvi2rgb_v1_0.gtcl`。新版成功调用子文件定义的过程并执行测试工程的互斥约束。这项测试覆盖原始脚本的载入机制。[Digilent 原始脚本](https://github.com/Digilent/vivado-library/blob/0362ce72d39eebc400fdabacff706ee7fa8ad564/ip/dvi2rgb/xgui/dvi2rgb_v1_3.tcl)

用 MiSTVGA 的固定提交 `6de2899da398524183b22484d996498793a50589` 导入 Arria V GX 工程，顶层为 `a5gx_mistvga_top`。对导出副本追加原始 DDR SDC。新版把三项 `source` 请求解析到真实子模块目录，上游仍缺少这三个辅助文件。两版建域和全部 329 条 CDC 路径相同，严格检查均以退出码 1 阻断。六次 `info exists` 及其依赖条件现归类为 12 项未解析 Tcl 诊断，保留现有的未覆盖行为。[MiSTVGA 原始约束](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/ip/ssram/memory/synthesis/submodules/memory_mem_if_ddr3_emif_0_p0.sdc)

## 固定 HDL 语料

使用仓库现有 SV 与 VHDL 脚本的 109 个本地锁定配置，加上 Cam2DVI 整板网表，两版执行相同工程和目标的 `analyze --quiet --require-clean --json … --suggest-sdc …`。排除运行时间和策略版本后，110 个配置的 CLI 退出码、完整 JSON、诊断顺序和建议 SDC 均一致。

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 4
build/bin/opencdc_tests '[constraints]'
opencdc analyze root.ocdc.json --quiet --require-clean --json result.json --html result.html
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

约束定向回归通过 116 个用例和 1,727 条断言。完整 CTest 通过 1,016 项。DMG 验证镜像完整性、应用签名和 SHA-256。包内 CLI 和桌面主程序均为 arm64，最低部署目标 macOS 15.0。

只读挂载 DMG 后，在 CLI、JSON、HTML 和 Cocoa 应用中复核表中的三个用例，均得到对应的通过与阻断结论。包内仍通过 800 时钟关系矩阵和后台报表导出测试。

DMG 的 SHA-256 为 `b725ee8f90382197366cf14e547efd23944165f1ca628445df69e76226e51858`。
