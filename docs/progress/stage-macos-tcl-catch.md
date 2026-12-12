# macOS Tcl catch 与约束错误分支

以本地提交 `96bb038` 和 Strict CDC 策略 234 为基线。旧版跳过 `catch`，因而无法读取正常结果或进入明确的错误分支。CSI2Rx 错误分支的缩减用例在旧版继续应用了后续的时钟互斥，使一条实际跨域路径从报告中消失。

策略 235 在当前约束解释器中执行 `catch` 脚本，区分成功、可确认的 Tcl 错误和控制流状态，并保留结果变量中的设计对象。`return -options` 可使用已知的返回码和层级重抛。详细选项字典和 Tcl 错误堆栈保留为待核验值。若脚本遇到未建模的命令或工具变量，`catch` 返回值与结果变量保持待核验，约束报告保留原始诊断。[Tcl catch](https://www.tcl-lang.org/man/tcl8.6/TclCmd/catch.htm) · [Tcl return](https://www.tcl-lang.org/man/tcl8.6/TclCmd/return.htm)

## 定向对照

使用本机 Tcl 8.5.9 核对退出状态、结果值和互斥声明次数。缩减设计有一条 `top.launch → top.q` 的潜在跨域路径。时钟对象用例使用 OpenCDC 的 `get_clocks`，并用 Tcl 过程验证对应的文本控制流。

| 约束情形 | 基线退出码 / 跨域路径 | 新版退出码 / 跨域路径 |
|---|---:|---:|
| 捕获成功结果、明确错误、退出循环或正常返回 | 5 / 1 | 0 / 0 |
| 捕获无效列表、已明确删除的变量或内层捕获结果 | 5 / 1 | 0 / 0 |
| 保留捕获结果中的时钟集合 | 1 / 1 | 0 / 0 |
| 使用 `return -options` 重抛后恢复 | 5 / 1 | 0 / 0 |
| CSI2Rx 成功分支 | 1 / 1 | 0 / 0 |
| CSI2Rx 错误分支重抛 | 1 / 0 | 1 / 1 |
| 求值 `catch` 参数时直接出错 | 5 / 1 | 1 / 1 |
| 捕获未建模的厂商操作 | 5 / 1 | 5 / 1 |
| 使用完整返回选项字典的字面值决定互斥 | 1 / 1 | 5 / 1 |

CSI2Rx 失败用例保留原始 `checkpoint unavailable` 诊断和一条未知时钟关系的跨域路径。未建模厂商命令保持待核验，测试没有使用宿主 Tcl 的命令缺失来推断厂商环境中的返回码。

## 原始工程输入

CSI2Rx 固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937` 的 OV13850 Vivado 脚本使用 `catch … RESULT` 分流成功与失败，再以 `return -code error $RESULT` 重抛。定向用例保留其分流语句并提供可确定的测试脚本体，实际 Vivado 检查点和位流命令留给厂商工具。[CSI2Rx 原始脚本](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/examples/ov13850_demo/ov13850_demo.runs/impl_1/ov13850_demo.tcl)

完整 MiSTVGA DDR 扩展工程使用固定提交 `6de2899da398524183b22484d996498793a50589` 和顶层 `a5gx_mistvga_top`。排除运行时间和策略版本后，两版报告一致，均有 329 条跨域路径、149 条诊断和 CLI 退出码 1。[MiSTVGA 原始 DDR 约束](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/ip/ssram/memory/synthesis/submodules/memory_mem_if_ddr3_emif_0_p0.sdc)

另用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 SV 和 VHDL 回归脚本的 109 个固定配置及 Cam2DVI 整板网表。排除运行时间和策略版本后，110 个配置的 CLI 退出码、完整 JSON、诊断顺序和建议 SDC 均一致。

## 本机回归

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。使用 arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 4
build/bin/opencdc_tests '[constraints]'
opencdc analyze vendor-fail.ocdc.json --quiet --require-clean --json result.json --html result.html
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向约束回归通过 132 个用例及 1,798 条断言。完整 CTest 通过 1,032 项，用时 33.15 秒。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，包内 CLI、JSON、HTML 和 Cocoa 桌面应用通过十三个定向用例，并通过 200 时钟 JSON 对照、800 时钟矩阵和后台报表导出测试。镜像完整性、应用 ad hoc 签名和 SHA-256 均通过校验。包内主程序均为 arm64，最低部署目标为 macOS 15.0。

DMG 的 SHA-256 为 `cddaceefc7aeb69435515c353f0325426421cf5ce3ba57f76b1b10151c0c87da`。
