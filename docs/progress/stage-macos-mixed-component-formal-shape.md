# macOS 混合语言组件局部接线

以 `0442ebf` 为基线，将 Strict CDC 更新到策略 197。VHDL 组件实例中的端口位选、切片和记录字段按组件声明计算扁平位偏移，再以声明顺序绑定等宽的 Verilog 端口。用已绑定的组件泛型解析数组边界，支持从字段继续选择数组元素。直接实例化 Verilog 时，局部选取使用 Verilog 声明的形状。 [IEEE 1076 端口子元素关联](https://0x04.net/~mwk/vstd/ieee-1076-2008.pdf#page=97) · [Vivado 混合语言端口类型](https://docs.amd.com/r/en-US/ug900-vivado-logic-simulation/Port-Mapping-and-Supported-Port-Types)

组件范围之外的索引和无法建立等宽位对应的部分映射在关联位置报告错误。没有固定布局或使用非整数索引的部分映射报告覆盖缺口。局部关联可以使用合法空切片，其位覆盖为零。内置 iCE40 和 Gowin 的 VHDL 声明只列出用于导入的部分端口，声明省略的端口继续采用对应厂商模型的布局。现有厂商组件测试覆盖了这一兼容行为。

## 最小复现

Verilog 模块用 `mask[3]` 使能 A 域寄存器到 B 域采样器的路径。VHDL 组件将该端口声明为 `std_logic_vector(0 to 3)`，因此第一个组件元素映射到 Verilog 的 `mask[3]`。

| 关联 | 策略 196 | 策略 197 |
|---|---|---|
| 整端口接入 `"1000"` | 退出 5，报告 `CDC-002` | 退出 5，报告同一条路径 |
| 逐位绑定，只有 VHDL 索引 0 为一 | 错接为 `4'b0001`，退出 0 | 接为 `4'b1000`，报告 `CDC-002` |
| 逐位绑定，只有 VHDL 索引 3 为一 | 错接为 `4'b1000`，退出 5 | 接为 `4'b0001`，退出 0 |
| 升序切片或移位后的降序切片 | 退出 1 | 还原整端口的位连接，退出 5 |

另一用例将组件的升序输出 `q(0)` 接入采样器。基线错接到 Verilog 的常量位并通过严格验收。策略 197 连接 `top.u.q[1]`，报告同一时钟对的真实跨域。回归还覆盖泛型决定的边界、对记录字段内的单元素数组取位、空切片、组件边界外索引和宽度不匹配。

## Microwatt UART 对照

使用固定到 `f341bed306a9a7281bf65200df8cc1f0a002617d` 的 Microwatt，许可证为 CC BY 4.0。Arty A7-100 JTAG 配置使用 `toplevel`、`xc7a100ticsg324-1L`、LiteDRAM、LiteEth 和 16550 UART，保留原始 `arty_a7.xdc` 和补充的 `mw_jtag.sdc`。副本中把 `uart_top` 组件的 `wb_dat_i` 改为 `0 to 7`。两处 UART 实例各把原来的整端口接线改为 `wb_dat_i(0)` 接原 Wishbone 数据的位 7，`wb_dat_i(1 to 7)` 接原数据的位 6 到 0。 [Microwatt 许可证](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/LICENSE) · [板卡配置](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/microwatt.core#L342) · [UART 接线](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/soc.vhdl#L882)

策略 196 报告两处切片方向错误且没有 CDC 结果。策略 197 下，两个正确接线版本均退出 3，RTL 统计和严格验收阻断项一致。172 条跨域逐条匹配指纹、发射端、捕获端、时钟对和规则命中，其中 100 条已同步。

用策略 196 的包内 CLI 对照 109 个固定工程配置。两版的诊断、时钟分析、跨域路径、建议 SDC 和严格验收结论均一致，未驱动诊断均为 1,352 条。SystemVerilog 和 VHDL 原始语料脚本分别完成 65 和 49 项检查，均退出 0。

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误，复用已验证的离线 slang 归档。

最终候选通过全部 997 项 CTest。DMG 完成镜像校验、应用签名检查、arm64 架构和系统 Tcl 链接验证，最低部署目标为 macOS 15.0。包内 CLI 和 Cocoa 桌面应用均让禁用跨域的逐位映射通过，并对升序切片启用的真实跨域报告阻断。复制到本地磁盘后复核了 SHA-256。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
