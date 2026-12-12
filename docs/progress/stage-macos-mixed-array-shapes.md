# macOS 混合语言数组端口布局

以 `2298963` 为基线，将 Strict CDC 更新到策略 192。slang 适配层记录固定数组各层的声明边界、元素位宽和符号性，以及打包结构字段在其所属结构内的位偏移。VHDL 对 Verilog 端口的外层索引绑定一个完整元素，下一次索引按该元素的声明范围计算。固定数组切片保留后续维度。数组元素中的打包结构继续支持字段关联。重叠检查使用每个关联的完整位区间，双向关联要求等宽。 [IEEE 1800-2017 第 7.4 节](https://rfsoc.mit.edu/6S965/_static/F25/documentation/1800-2017.pdf#page=148)

这是 OpenCDC 的接线模型。混合类型能否通过综合或仿真取决于源工程所用工具及其支持的接口类型。 [Vivado UG900 接口类型](https://docs.amd.com/r/2024.2-English/ug900-vivado-logic-simulation/Port-Mapping-and-Supported-Port-Types)

## 最小复现

`q` 声明为 `[1:0][3:2]`。VHDL 通过 `q(1) => word_out` 连接两位，并在时钟 B 采样 `word_out(3)`。基线截取一位并补零，退出 0。候选连接整个元素，报告一条从时钟 A 到 B 的 `CDC-002`，退出 5。

| 回归夹具 | 策略 191 | 策略 192 |
|---|---|---|
| 升序外层索引 `q(0) => data_word` | 退出 0，漏报跨域 | 退出 5，发射位为 `top.u.q[3]` |
| 命名有符号元素 `typed(2)` 连接更宽目标 | 退出 0，高位被补零 | 退出 5，符号位跨域保留 |
| `packets(2).words(1)(-3)` | 退出 1，字段选择未解析 | 退出 5，发射位为 `top.u.packets[9]` |
| `unpacked(3)(10)` | 退出 5，形式端口未建模 | 退出 5，报告实际发射端和接收端 |
| 超出外层边界的 `q(2)` | 退出 0，使用扁平位索引 | 退出 1，报告外层索引越界 |
| 两位双向元素接到一位信号 | 退出 0，误作一位连接 | 退出 1，报告位宽错误 |

同域回归按 IR 检查三维输入及打包字段的精确位偏移。其他断言覆盖单元素和嵌套切片、空切片、重叠关联、匿名打包元素的零扩展，以及非零边界元素的嵌套位选。

以等价的原生 SystemVerilog 赋值对照匿名元素和命名有符号元素的扩宽结果。两组验收结论、跨域端点及规则逐项一致。在原生 SV 中，当前 slang 对匿名有符号 `[0:1][3:2]` 数组的 `q[0][3]` 仍会报告内层索引越界。混合夹具使用整行写入与 VHDL 嵌套位选来验证所声明的索引。

## 固定工程

Microwatt 混合语言夹具固定到 `f341bed306a9a7281bf65200df8cc1f0a002617d`，使用 CC BY 4.0 许可证。Arty A7-100 JTAG 配置顶层为 `toplevel`，器件为 `xc7a100ticsg324-1L`，启用 LiteDRAM、LiteEth 和 16550 UART。夹具使用原始 `arty_a7.xdc` 和补充的 `mw_jtag.sdc`，包含 VHDL 实例化 Verilog `uart_top` 的接线。 [Microwatt 许可证](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/LICENSE) · [A7-100 配置](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/microwatt.core#L342) · [UART 接线](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/soc.vhdl#L882)

以此前 DMG 内的策略 191 CLI 对照 109 个固定工程配置。诊断、时钟分析、跨域路径、建议 SDC 和验收结论均一致。两版各有 1,352 条未驱动诊断。Microwatt JTAG 的 172 条跨域路径均一致。

原始 SystemVerilog 和 VHDL 语料脚本均返回 0，分别记录 65 项和 49 项通过。

## 本机构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误。完整 CTest 和 CPack 中间产物放在临时 RAM 卷。三份既有 Cam2DVI 回归 JSON 经逐字节核对后改用文件系统透明压缩。

完整 CTest 通过 996 项。DMG 通过镜像完整性、SHA-256、应用签名、arm64 架构与系统 Tcl 链接检查。包内 CLI 与测试二进制逐字节一致。CLI 和原生桌面应用均通过同域正例，在数组端口反例中报告一条跨域阻断。CLI 和桌面的最低部署目标均为 macOS 15.0。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
GIT_ALLOW_PROTOCOL=file bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
GIT_ALLOW_PROTOCOL=file bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
