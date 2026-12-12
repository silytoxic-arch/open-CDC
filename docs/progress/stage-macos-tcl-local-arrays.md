# macOS Tcl 本地数组

以本地提交 `e54e9ae` 和 Strict CDC 策略 231 为基线。旧版可读取显式赋值的 `$name(index)`，原始 MiSTVGA DDR 约束仍会在 `array names` 和 `array set` 处停止，无法使用已提供的 DDR 引脚表。数组的存在、空集合和删除也需要有独立状态，才能正确清理上一轮留下的引脚数据。

策略 232 支持分析器已知数组的 `array set`、`names`、`exists`、`size`、`get` 和 `unset`，以及 `info exists` 和 `unset` 对数组和元素的查询与删除。赋值先用系统 Tcl 校验完整键值列表，重复键取最后一次赋值。可按 Tcl 模式筛选键，删除匹配项时按集合操作。需要返回多个匹配项的 `names` 或 `get` 会因遍历顺序待核验而阻断，已知数组的 `size` 可直接返回精确基数。[Tcl array 文档](https://www.tcl-lang.org/man/tcl8.6/TclCmd/array.htm)

系统 Tcl 接收固定命令和字面参数。分析状态保存在约束解释器内。缺少工具提供的全局数组时，报告具体变量并保留依赖约束待核验。含复杂引号的输出列表在无法按现有列表语义表示时也保持待核验。

## 定向对照

缩减工程有一条 `top.launch → top.q` 的潜在跨域路径。测试 Tcl 根据数组的已知值决定是否声明互斥。本机 Tcl 8.5.9 核对了成功用例的声明行为，以及格式错误、标量冲突和空数组的语义。

| 约束情形 | 基线退出码 / 跨域路径 | 新版退出码 / 跨域路径 |
|---|---:|---:|
| 原始 MiSTVGA 数组循环与已知单实例数据库 | 1 / 1 | 0 / 0 |
| 原始 MiSTVGA 数组循环，缺少输入数据库 | 1 / 1 | 1 / 1 |
| 创建空数组，查询存在性、基数和键 | 5 / 1 | 0 / 0 |
| 带空格的键、删除元素、按模式删除及整数组删除 | 5 / 1 | 0 / 0 |
| 正则筛选至单一键 | 5 / 1 | 0 / 0 |
| 格式错误的键值列表，保留先前值 | 5 / 1 | 1 / 1 |
| 两个匹配键的顺序待核验 | 5 / 1 | 5 / 1 |
| 查询未提供的 `::env` | 5 / 1 | 5 / 1 |
| 对标量运行 `array set` | 5 / 1 | 1 / 1 |

## 原始 MiSTVGA 约束

定向用例使用来自固定提交 `6de2899da398524183b22484d996498793a50589` 的原始 DDR SDC 第 158–164 行，覆盖枚举实例、清理旧引脚数组和加载实例引脚表。实验输入由测试约束提供一个已知实例和一项过期引脚；载入后核对新引脚值及旧项删除。CLI 测试也覆盖首次调用系统 Tcl 就编码 `array names` 路径的情况。[MiSTVGA 原始 DDR 约束](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/ip/ssram/memory/synthesis/submodules/memory_mem_if_ddr3_emif_0_p0.sdc)

完整扩展工程使用同一固定提交，顶层 `a5gx_mistvga_top`。两版的完整时钟与 CDC 结果一致，共 329 条跨域路径和 149 条诊断，CLI 均退出 1。第 158 行从未支持的 `array` 命令诊断细化为 `CON-TCL-DEFERRED-VALUE`，指出缺少 `memory_mem_if_ddr3_emif_0_p0_ddr_db`。完整工程的外部时序表和引脚库仍待提供。

另用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 SV 和 VHDL 回归脚本的 109 个固定配置及 Cam2DVI 整板网表。排除运行时间和策略版本后，110 个配置的 CLI 退出码、完整 JSON、诊断顺序和建议 SDC 均一致。

## 本机回归

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。使用 arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 4
build/bin/opencdc_tests '[constraints]'
opencdc analyze original-known.ocdc.json --quiet --require-clean --json result.json --html result.html
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向约束回归通过 126 个用例及 1,772 条断言。完整 CTest 通过 1,026 项，用时 32.87 秒。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，包内 CLI、JSON、HTML 和 Cocoa 桌面应用通过九个定向用例，并通过 200 时钟 JSON 对照、800 时钟矩阵及后台报表导出测试。镜像完整性、应用 ad hoc 签名和 SHA-256 均通过校验。包内主程序均为 arm64，最低部署目标为 macOS 15.0。

DMG 的 SHA-256 为 `2a6d536e10baeaad020e8af3b45a9d8b84127f7593e864da4709d5f9fe06b850`。
