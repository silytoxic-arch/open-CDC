# macOS Tcl 字符串与列表运算

以本地提交 `2249e97` 和 Strict CDC 策略 232 为基线。旧版会把带引号的单一列表元素拆成两项，接受无效列表和多余的 `llength` 参数，并忽略 `lindex` 的后续索引。基线的五个定向用例因此错误声明了时钟互斥，隐藏了实际跨域路径并通过了严格检查。

策略 233 使用本机 Tcl 处理具体文本的 `list`、`concat`、`llength`、`lindex`、`join`，以及 `string map`、`compare`、`length`、`match`、`equal`。具体文本的 `foreach` 使用相同的列表解析规则。设计对象集合和待求值的时钟周期保留已有类型与传播方式。需要具体文本的命令会报告无法解析的集合或依赖值。系统 Tcl 接收固定命令和已替换的字面参数。[Tcl join](https://www.tcl-lang.org/man/tcl8.6/TclCmd/join.htm) · [Tcl string](https://www.tcl-lang.org/man/tcl8.6/TclCmd/string.htm)

## 定向对照

基线和新版使用同一条 `top.launch → top.q` 发射与捕获路径。测试约束依据 Tcl 结果决定是否声明时钟互斥。本机 Tcl 8.5.9 独立核对了输入是否有效以及互斥命令是否实际执行。

| 约束情形 | 基线退出码 / 跨域路径 | 新版退出码 / 跨域路径 |
|---|---:|---:|
| 引号中带空格的单一列表元素 | 0 / 0 | 5 / 1 |
| 带未闭合花括号的无效列表 | 0 / 0 | 1 / 1 |
| 带多余参数的 `llength` | 0 / 0 | 1 / 1 |
| 两层 `lindex` 索引 | 0 / 0 | 5 / 1 |
| `foreach` 遍历带空格的单一元素 | 0 / 0 | 5 / 1 |
| 保留字面引号和嵌套元素的 `list` | 0 / 0 | 0 / 0 |
| `join` 的列表分隔与 `concat` 的空白处理 | 5 / 1 | 0 / 0 |
| Unicode 长度、模式匹配和大小写无关比较 | 5 / 1 | 0 / 0 |
| 原始 MiSTVGA 引脚处理片段，提供已知引脚表 | 1 / 1 | 0 / 0 |
| 连接未解析的命令结果或设计对象集合 | 5 / 1 | 5 / 1 |

前五个用例恢复了未知关系的一条跨域路径。无效列表和多余参数分别保留原始 Tcl 错误，合法但未命中互斥条件的用例按跨域路径阻断。

## 原始 MiSTVGA 约束

定向用例从固定提交 `6de2899da398524183b22484d996498793a50589` 提取原始 DDR SDC 第 158–195 行，测试工程单独提供一个 DDR 实例和引脚表。用例核对 `*:core|*:ddr` 层级前缀、两层 `join` 展开的 DQ 列表，以及拼接后的地址和命令引脚。[MiSTVGA 原始 DDR 约束](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/ip/ssram/memory/synthesis/submodules/memory_mem_if_ddr3_emif_0_p0.sdc)

完整扩展工程使用同一固定提交和顶层 `a5gx_mistvga_top`。排除运行时间和策略版本，两版的完整报告一致，共 329 条跨域路径和 149 条诊断，CLI 均退出 1。完整工程仍需提供厂商 DDR 时序表和引脚数据库。

另用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 SV 和 VHDL 回归脚本的 109 个固定配置及 Cam2DVI 整板网表。排除运行时间和策略版本后，110 个配置的 CLI 退出码、完整 JSON、诊断顺序和建议 SDC 均一致。

## 本机回归

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。使用 arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 4
build/bin/opencdc_tests '[constraints]'
opencdc analyze original.ocdc.json --quiet --require-clean --json result.json --html result.html
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向约束回归通过 128 个用例及 1,778 条断言。完整 CTest 通过 1,028 项，用时 32.83 秒。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，包内 CLI、JSON、HTML 和 Cocoa 桌面应用通过十一个定向用例，并通过 200 时钟 JSON 对照、800 时钟矩阵和后台报表导出测试。镜像完整性、应用 ad hoc 签名和 SHA-256 均通过校验。包内主程序均为 arm64，最低部署目标为 macOS 15.0。

DMG 的 SHA-256 为 `051bb809bc9839b6919a11ec2a410c82cc61728013724d2843e04fec381bb228`。
