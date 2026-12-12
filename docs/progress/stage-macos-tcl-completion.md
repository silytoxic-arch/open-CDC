# macOS Tcl 完成状态与约束控制流

以本地提交 `ec21910` 和 Strict CDC 策略 233 为基线。旧实现把过程的 `return -code error` 当作成功值，忽略 `return -level`，也可能在命令替换中的 `return` 或 `break` 触发后继续执行消费该结果的约束。十个定向用例因此错误声明了时钟互斥，使跨域路径消失并通过严格检查。

策略 234 在词语替换、过程、载入脚本及循环之间传播 Tcl 完成状态。过程和 `source` 在对应边界处理返回层级，循环在相应位置处理 `break` 和 `continue`。直接的 `error`、异常返回与非法循环退出会产生 `CON-TCL-SCRIPT-ERROR`，并指向原始文件及行号。独立约束文件可继续分析。macOS 使用系统 Tcl 解析 `return` 选项，结果值及其设计对象由 OpenCDC 保管。[Tcl return](https://www.tcl-lang.org/man/tcl8.6/TclCmd/return.htm) · [Tcl break](https://www.tcl-lang.org/man/tcl8.6/TclCmd/break.htm)

## 定向对照

缩减工程包含 `top.launch → top.q` 的潜在跨域路径。约束脚本根据 Tcl 完成状态决定是否声明互斥。以本机 Tcl 8.5.9 核对实际退出状态及互斥命令调用次数。

| 约束情形 | 基线退出码 / 跨域路径 | 新版退出码 / 跨域路径 |
|---|---:|---:|
| 两个厂商错误返回形式、`source` 中的错误返回、过程体内无循环的 `break` | 0 / 0 | 1 / 1 |
| 替换中的提前 `return`、`-level 0` 和跨 `source` 的两层返回 | 0 / 0 | 5 / 1 |
| 由过程传出的 `break`、`continue` 和替换中的直接 `break` | 0 / 0 | 5 / 1 |
| `break` 带多余参数 | 5 / 1 | 1 / 1 |
| 显式 `error` 后的互斥声明 | 5 / 0 | 1 / 1 |
| 顶层普通 `return` | 5 / 1 | 5 / 1 |
| `source` 正常返回 | 0 / 0 | 0 / 0 |
| 正常退出循环后应用有效约束、合法 `return -options` | 5 / 1 | 0 / 0 |

十个旧版误放行用例均恢复一条未知时钟关系的跨域路径。显式 `error` 用例也恢复同一路径，后续时钟声明保持未执行。载入脚本中的错误诊断指向子脚本第 1 行。单元回归还核对 `for` 更新步中的 `break`、取消消费失败的替换值，以及随后读取独立文件。

## 原始工程输入

CSI2Rx 固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937` 的 Vivado 生成脚本包含 `return -code error` 及带 `$RESULT` 的错误返回。定向验证保留这两条原始语句，由测试过程提供触发条件和结果值。同一提交的 OV13850 Vivado 工程在固定语料对照中报告 66 条跨域路径。[CSI2Rx 原始脚本](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/examples/ov13850_demo/ov13850_demo.runs/impl_1/ov13850_demo.tcl)

使用 MiSTVGA 固定提交 `6de2899da398524183b22484d996498793a50589` 和顶层 `a5gx_mistvga_top` 对照原始 DDR 扩展工程。两版均报告 329 条跨域路径和 149 条诊断，CLI 退出码为 1。排除时间和策略版本后，完整分析报告一致。该工程仍需提供厂商 DDR 时序表及数据库。[MiSTVGA 原始 DDR 约束](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/ip/ssram/memory/synthesis/submodules/memory_mem_if_ddr3_emif_0_p0.sdc)

另用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 SV 和 VHDL 回归脚本的 109 个固定配置及 Cam2DVI 整板网表。排除运行时间和策略版本后，110 个配置的 CLI 退出码、完整 JSON、诊断顺序和建议 SDC 均一致。

## 本机回归

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。使用 arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 4
build/bin/opencdc_tests '[constraints]'
opencdc analyze vendor.ocdc.json --quiet --require-clean --json result.json --html result.html
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向约束回归通过 130 个用例及 1,790 条断言。完整 CTest 通过 1,030 项，用时 32.85 秒。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，包内 CLI、JSON、HTML 和 Cocoa 桌面应用通过十六个定向用例，并通过 200 时钟 JSON 对照、800 时钟矩阵和后台报表导出测试。镜像完整性、应用 ad hoc 签名和 SHA-256 均通过校验。包内主程序均为 arm64，最低部署目标为 macOS 15.0。

DMG 的 SHA-256 为 `8a8376557dd9d69c1bb370d99fe4b3f6f40cec88ffbec0ddc0dec0d2f28a346e`。
