# macOS Tcl 命令替换边界

以本地提交 `d0ba141` 和 Strict CDC 策略 228 为基线。旧版会在 Tcl 内层脚本的引号、花括号或注释中的 `]` 提前结束命令替换。多行字符串中的 `set_clock_groups` 因此可能被当作命令执行，导致 A 与 B 之间的路径从 CDC 模型中消失。旧版在这个用例中同时报告了约束解析错误并阻断严格检查。本机 Tcl 8.5.9 将整段字符串作为一个列表项，互斥命令调用次数为 0。[Tcl 语法参考](https://www.tcl-lang.org/man/tcl8.6/TclCmd/Tcl.htm)

策略 229 让 Tcl 分词、普通词语替换和表达式共用命令替换边界。边界识别覆盖引号、花括号、注释、转义和嵌套替换。嵌套脚本保留物理换行，未知命令可报告实际命令所在行。工程仍可使用 `bus[3]` 和 `bus[*]` 等已有的 HDL 选择器。

## 缩减工程

两个主时钟分别驱动发射与捕获寄存器，Tcl 约束决定是否声明互斥。定向验证核对了时钟关系、`top.launch → top.q`、Strict CDC 退出码和报告诊断。

| 约束情形 | 基线退出码 / 跨域路径 | 新版退出码 / 跨域路径 |
|---|---:|---:|
| 引号中包含多行互斥命令文本 | 1 / 0 | 5 / 1 |
| 内层花括号中包含 `]` | 1 / 1 | 0 / 0 |
| 内层引号中包含 `]` | 1 / 1 | 0 / 0 |
| 内层注释中包含 `]` | 1 / 1 | 0 / 0 |
| 内层注释之后出现未知命令 | 1 / 1 | 5 / 1 |
| 注释行末有两个反斜杠，下一行执行赋值 | 5 / 1 | 0 / 0 |
| 直接声明互斥的对照工程 | 0 / 0 | 0 / 0 |

第一个用例恢复一条未知时钟关系的跨域路径，Strict CDC 按该路径阻断。未知命令用例保留同一条路径，`CON-TCL-DEFERRED-COMMAND` 指向第 6 行的 `vendor_probe`，其后的赋值保持未执行。独立 Tcl 对照确认，注释末尾的两个反斜杠相互转义，下一行的赋值应正常执行。合法用例均得到明确的互斥关系。

## 原始约束验证

使用固定提交 `0362ce72d39eebc400fdabacff706ee7fa8ad564` 中的两个 Digilent Tcl 文件，MIT 许可。通过 Git blob SHA 核对本地文件。将它们放在包含 `]` 和空格的目录，测试工程通过 `[file join … {dir]with spaces} …]` 装入原始 `dvi2rgb_v1_3.tcl`。新版载入嵌套脚本并成功调用其中的过程。CLI 退出码由 1 变为 0，测试约束成功声明互斥关系，跨域路径计数从 1 降为 0。[Digilent 原始脚本](https://github.com/Digilent/vivado-library/blob/0362ce72d39eebc400fdabacff706ee7fa8ad564/ip/dvi2rgb/xgui/dvi2rgb_v1_3.tcl)

同时对照包含原始 DDR SDC 的 MiSTVGA 扩展工程，固定提交 `6de2899da398524183b22484d996498793a50589`，顶层 `a5gx_mistvga_top`。两版的 329 条跨域路径、时钟分析、162 条诊断和 CLI 退出码 1 一致。严格检查仍报告原有的辅助脚本缺失与厂商工具流程待核验项。[MiSTVGA 原始 DDR 约束](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/ip/ssram/memory/synthesis/submodules/memory_mem_if_ddr3_emif_0_p0.sdc)

## 固定 HDL 语料

对照 SV 和 VHDL 回归脚本中的 109 个固定配置和 Cam2DVI 整板网表。对两版运行相同的 `analyze --quiet --require-clean --json … --suggest-sdc …`，比较退出码、完整 JSON、诊断顺序与建议 SDC。排除运行时间和策略版本后，109 个配置完全一致。SNES_MiSTer 的三个 `CON-UNMATCHED` 诊断分别从第 3、6、6 行修正到实际调用 `get_pins` 的第 4、7、7 行。110 个配置的模型、跨域路径、严格验收结论、退出码与建议 SDC 均一致。

## 本机回归

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。使用 arm64 Release 构建，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 4
build/bin/opencdc_tests '[constraints]'
opencdc analyze quoted-text.ocdc.json --quiet --require-clean --json result.json --html result.html
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向回归通过 121 个用例及 1,749 条断言。完整 CTest 通过 1,021 项。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，在包内 CLI、JSON、HTML 和 Cocoa 应用中复测七个缩减用例。包内同时通过 200 时钟报告内容对照、800 时钟矩阵和后台报表导出测试。镜像完整性、应用 ad hoc 签名和 SHA-256 均通过校验。两个可执行文件均为 arm64，最低部署目标为 macOS 15.0。

DMG 的 SHA-256 为 `fc0ef80ca5ad5439f6c18b3655bf08517615748027767521bb137c46a512e4ef`。
