# macOS 混合语言形式端口索引

以 `f08fcf5` 为基线，将 Strict CDC 更新到策略 190。VHDL 实例化 Verilog 时，索引按端口或单维打包字段的声明边界换算。嵌套切片保留父切片的索引和方向。切片和单比特选择仍按无符号值绑定；整端口和整个打包字段保留各自的符号性。

方向不符、越界、对单比特再次选择以及形式端口位重叠均在端口映射处报告 `VHDL-PORT-MAP`。静态索引先检查范围，再计算位偏移。空形式切片目前无法建模，报告 `IR-UNSUPPORTED-PORT` 并阻断严格验收。 [IEEE 1076-2019 切片定义](https://www.0x04.net/~mwk/vstd/ieee-1076-2019.pdf#page=144)

## 最小复现

| 夹具 | 策略 189 | 策略 190 |
|---|---|---|
| 升序输出使用降序切片 | 退出 0，错误绑定两位 | 退出 1，报告方向不符 |
| 空切片关联到有宽度的目标 | 退出 0，错误绑定两位 | 退出 5，报告未建模且不接线 |
| 同域的输入与输出位选择 | 退出 1，索引被重编号 | 退出 0，按 IR 逐位核对接线 |
| `descending(7 downto 5)(7 downto 6)(6)` | 退出 1，误报越界 | 退出 5，`top.u.descending[6]` → `top.sample` |
| `payload.nested.value(-4 to -2)(-3)` | 退出 1，误报越界 | 退出 5，`top.u.payload[2]` → `top.sample` |

两个跨域反例均从 A 发射、由 B 接收，各报告一条 `CDC-002`。其他回归覆盖单元素声明、负索引、整数上界、父切片边界和重叠关联。

## 固定工程

Microwatt 混合语言夹具固定到 `f341bed306a9a7281bf65200df8cc1f0a002617d`，使用 CC BY 4.0 许可证。Arty A7-100 JTAG 配置顶层为 `toplevel`，器件为 `xc7a100ticsg324-1L`，启用 LiteDRAM、LiteEth 和 16550 UART。夹具使用原始 `arty_a7.xdc` 和补充的 `mw_jtag.sdc`。VHDL SoC 中包含 Verilog `uart_top`。 [Microwatt 许可证](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/LICENSE) · [A7-100 配置](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/microwatt.core#L342) · [UART 接线](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/soc.vhdl#L882)

以此前 DMG 内的策略 189 CLI 对照 109 个固定工程配置。诊断、时钟分析、跨域路径、建议 SDC 和验收结论逐项一致，两版各有 1,352 条未驱动诊断。Microwatt JTAG 的 172 条跨域路径均一致。

原始 SystemVerilog 和 VHDL 语料脚本均返回 0，分别记录 65 项和 49 项通过。

## 本机构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误。使用临时 RAM 卷保存完整 CTest 和 CPack 的中间产物。四份既有 Cam2DVI 回归 JSON 经逐字节核对后改用文件系统透明压缩。

完整 CTest 通过 996 项。DMG 通过镜像完整性、SHA-256、本地应用签名、arm64 架构和系统 Tcl 链接检查。包内 CLI 与测试二进制逐字节一致。CLI 与原生桌面应用均通过同域正例，并对打包字段反例报告一条阻断验收的跨域。CLI 与桌面的最低部署目标均为 macOS 15.0。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
GIT_ALLOW_PROTOCOL=file bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
GIT_ALLOW_PROTOCOL=file bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
