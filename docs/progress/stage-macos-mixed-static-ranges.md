# macOS 混合语言静态范围和空切片

以 `88ce176` 为基线，将 Strict CDC 更新到策略 191。VHDL 实例化 Verilog 时，端口和打包字段的切片可以使用显式范围、整数子类型、`'range` 或 `'reverse_range`。属性保留所选维度的边界和方向。动态维度、零维度及超出维数的维度参数都会报错。枚举范围不能作为 Verilog 端口的整数索引。

空形式切片的方向仍须匹配。方向匹配时，边界可以超出原范围，切片占零位并且不参与关联覆盖。它可以关联 `open` 或零位宽实参。有宽度的实参会在关联处报告 `VHDL-MIXED-WIDTH`。这些规则描述 OpenCDC 的跨语言接线模型。 [IEEE 1076-2019 第 8.5 节](https://www.0x04.net/~mwk/vstd/ieee-1076-2019.pdf#page=144)

## 最小复现

| 接线 | 策略 190 | 策略 191 |
|---|---|---|
| `descending(shape'reverse_range) => sampled_bus`，接收端读取位 6 | 按单比特接线并补零，退出 0 | 连接三位，报告一条 `CDC-002`，退出 5 |
| `descending(window)(6) => selected`，`window` 是整数子类型 | 报告索引求值错误，退出 1 | 接线至位 6，报告一条 `CDC-002`，退出 5 |
| 空切片和有宽度的同域接线并存 | 报告不支持，退出 5 | 空切片占零位，同域接线通过，退出 0 |
| 空切片关联到有宽度的信号 | 报告不支持，退出 5 | 在关联处报告位宽错误，退出 1 |
| `'reverse_range` 的维度为 0 或运行时信号 | 误通过，退出 0 | 报告维度参数无效，退出 1 |

范围属性复现的发射端为 `top.u.descending[6]`，时钟 A，接收端为 `top.sample`，时钟 B。回归还覆盖第二维、内联整数子类型、不可静态求值的属性维度，以及输入、输出和双向端口的空切片。IR 断言核对空切片未占用相邻有效位。

## 固定工程

Microwatt 混合语言夹具固定到 `f341bed306a9a7281bf65200df8cc1f0a002617d`，使用 CC BY 4.0 许可证。Arty A7-100 JTAG 配置顶层为 `toplevel`，器件为 `xc7a100ticsg324-1L`，启用 LiteDRAM、LiteEth 和 16550 UART。夹具使用原始 `arty_a7.xdc` 和补充的 `mw_jtag.sdc`，包含 VHDL 实例化 Verilog `uart_top` 的接线。 [Microwatt 许可证](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/LICENSE) · [A7-100 配置](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/microwatt.core#L342) · [UART 接线](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/soc.vhdl#L882)

对照此前 DMG 内的策略 190 CLI，109 个固定工程配置的诊断、时钟分析、跨域路径、建议 SDC 和验收结论逐项一致。两版各有 1,352 条未驱动诊断。Microwatt JTAG 的 172 条跨域路径均一致。

原始 SystemVerilog 和 VHDL 语料脚本均返回 0，分别记录 65 项和 49 项通过。

## 本机构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误。完整 CTest 和 CPack 的中间产物放在临时 RAM 卷。三份既有 Cam2DVI 回归 JSON 经逐字节核对后改用文件系统透明压缩。

完整 CTest 通过 996 项。DMG 通过镜像完整性、SHA-256、应用签名、arm64 架构及系统 Tcl 链接检查。包内 CLI 与测试二进制逐字节一致。CLI 和原生桌面应用均通过空切片正例，并对范围属性复现报告一条跨域阻断。CLI 和桌面的最低部署目标均为 macOS 15.0。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
GIT_ALLOW_PROTOCOL=file bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
GIT_ALLOW_PROTOCOL=file bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
