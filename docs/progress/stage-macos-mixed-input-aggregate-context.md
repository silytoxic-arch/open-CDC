# macOS 混合语言输入聚合

以 `1ee6817` 为基线，将 Strict CDC 更新到策略 198。VHDL 组件实例的输入表达式使用组件声明的类型和索引范围作为求值上下文。具名数组聚合与记录聚合先在 VHDL 类型中完成排列和填充，再按 Verilog 端口位宽处理补零、符号扩展或截断。直接实例化时，根据 Verilog 端口声明的范围构建一维聚合上下文，包含非零下界、负索引和单元素向量。 [IEEE 1076-2019 具名聚合规则](https://www.0x04.net/~mwk/vstd/ieee-1076-2019.pdf#page=165) · [聚合范围](https://www.0x04.net/~mwk/vstd/ieee-1076-2019.pdf#page=168)

内置厂商模型的整端口关联沿用模型提供的端口布局，兼容仅用于导入的简化组件声明。无法从有效选项推导范围的无约束聚合报告诊断并停止求值。

## 最小复现

Verilog 子模块通过输入 `mask` 使能 A 域状态寄存器到 B 域采样器的路径。对于四位实例，`mask[3]` 为使能。VHDL 组件可将同一端口声明为 `0 to 3`，此时 VHDL 索引 0 对应 Verilog 的位 3。

| 关联 | 策略 197 | 策略 198 |
|---|---|---|
| 升序 VHDL 聚合，只有索引 0 为一 | 错接为 `4'b0001`，退出 0 | 接为 `4'b1000`，报告 `CDC-002` |
| 升序 VHDL 聚合，只有索引 3 为一 | 错接为 `4'b1000`，退出 5 | 接为 `4'b0001`，退出 0 |
| VHDL 端口声明为 `11 downto 8`，只有索引 11 为一 | 误报索引越界，退出 1 | 接为 `4'b1000`，报告 `CDC-002` |
| 组件输入使用具名记录聚合 | 记录字段误作数组索引，退出 1 | 按记录字段顺序接线，报告 `CDC-002` |
| 直接实例化的 Verilog 输入范围为 `[-1:2]` | 误报负索引越界，退出 1 | 接为 `4'b1000`，报告 `CDC-002` |

回归核对了短无符号聚合先在组件宽度中求值再补零、短有符号聚合在跨语言边界正确扩展、直接实例使用多个声明范围以及无约束聚合的错误诊断。

## Microwatt UART 对照

使用固定到 `f341bed306a9a7281bf65200df8cc1f0a002617d` 的 Microwatt，许可证为 CC BY 4.0。Arty A7-100 JTAG 配置使用 `toplevel`、`xc7a100ticsg324-1L`、LiteDRAM、LiteEth 和 16550 UART，保留原始 `arty_a7.xdc` 和补充的 `mw_jtag.sdc`。在副本中，将 `uart_top.wb_dat_i` 的 VHDL 组件声明改为 `0 to 7`。两路 UART 的实际端口分别以具名聚合将原 Wishbone 数据的位 7 到 0 对应到 VHDL 索引 0 到 7。 [Microwatt 许可证](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/LICENSE) · [板卡配置](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/microwatt.core#L342) · [UART 接线](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/soc.vhdl#L882)

策略 197 将两个 UART 写入字节的位序反转。策略 198 的 IR 中，具名聚合和原始切片都绑定至同一条 `wb_dat_i(...dat[7:0])` 连线。两个正确接线版本的 RTL 统计、172 条跨域的指纹、端点、时钟对、规则命中及严格验收阻断项一致。写数据位序根据实际 IR 核对。

用上一版 DMG 中策略 197 的 CLI 对照 109 个固定工程配置。两版的诊断、时钟分析、跨域路径、建议 SDC 和严格验收结论均一致，未驱动诊断均为 1,352 条。SystemVerilog 和 VHDL 原始语料脚本分别完成 65 和 49 项检查，均退出 0。

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误，复用已验证的离线 slang 归档。

997 项 CTest 全部通过。DMG 通过镜像校验、应用签名检查、arm64 架构及系统 Tcl 链接检查，最低部署目标为 macOS 15.0。包内 CLI 和 Cocoa 桌面应用均通过禁用用例，并对启用跨域的升序聚合报告一条阻断。复制到本地磁盘后复核了 SHA-256。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
