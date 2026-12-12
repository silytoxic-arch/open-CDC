# macOS 混合语言组件端口顺序

以 `c7c34a4` 为基线，将 Strict CDC 更新到策略 195。VHDL 组件实例的位置端口关联按组件声明的顺序找到形式端口，再以名称绑定 Verilog 端口。一项声明列出的多个端口分别占用位置。位置和具名关联可以在同一端口映射中使用，后续重叠检查依据绑定到的实际端口。没有组件声明的直接实例继续使用 Verilog 端口顺序。 [IEEE 1076-2019 关联顺序](https://www.0x04.net/~mwk/vstd/ieee-1076-2019.pdf#page=111)

## 最小复现

VHDL 组件交换了时钟和数据端口在声明中的先后顺序，输出和默认使能端口也与 Verilog 声明顺序不同。具名映射把 `top.u.state` 接到 B 域的 `top.sample`，报告一条 `CDC-002`。策略 194 的等价位置映射错误交叉连接时钟和数据，并使父模块的采样信号未驱动。策略 195 生成与具名映射一致的接线，报告同一条 A 到 B 的跨域。

| 夹具 | 策略 194 | 策略 195 |
|---|---|---|
| 省略默认使能的位置映射 | 退出 5，未驱动，未找到跨域 | 退出 5，报告 `CDC-002` |
| 显式接零的位置映射 | 退出 1，尝试向常量接输出 | 退出 0，严格验收通过 |

回归覆盖默认使能的显式 `open`、带具名输出的位置关联、接入零值、超出组件端口数量的实参以及组件端口在 Verilog 中找不到同名项的情况。后两种情形报告 `VHDL-PORT-MAP` 并阻断严格验收。

## Microwatt UART 对照

使用固定到 `f341bed306a9a7281bf65200df8cc1f0a002617d` 的 Microwatt，许可证为 CC BY 4.0。Arty A7-100 JTAG 配置使用 `toplevel`、`xc7a100ticsg324-1L`、LiteDRAM、LiteEth 和 16550 UART。两份工程均使用原始 `arty_a7.xdc` 与补充的 `mw_jtag.sdc`。在副本中，仅移除 `soc.vhdl` 的 `uart0: uart_top` 和 `uart1: uart_top` 端口映射左边的端口名和 `=>`，保留实际信号和关联顺序。组件省略了 Verilog 模块声明中的 `wb_sel_i`，其后多个端口的位置随之不同。 [Microwatt 许可证](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/LICENSE) · [A7-100 配置](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/microwatt.core#L342) · [UART 接线](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/soc.vhdl#L882)

策略 194 分析位置映射副本时退出 1，报告四处 `VHDL-TARGET` 且没有 CDC 结果。策略 195 恢复 172 条跨域，其中 100 条已同步。路径指纹、发射端、捕获端、时钟对、规则命中及严格验收阻断项均与原始具名工程一致。两种正确接线都因工程已有的质量问题退出 3。

用包内策略 194 CLI 对照 109 个固定工程配置。两版的诊断、时钟、跨域路径、建议 SDC 和验收结论完全一致，未驱动诊断均为 1,352 条。SystemVerilog 和 VHDL 原始语料脚本分别完成 65 和 49 项检查，均退出 0。

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误，复用经过验证的离线 slang 归档。

完整 CTest 通过 997 项。DMG 完成镜像校验、应用签名检查、arm64 架构与系统 Tcl 链接检查，最低部署目标为 macOS 15.0。包内 CLI 和 Cocoa 桌面应用都让显式接零的用例通过，并对位置开路触发的真实跨域给出一条阻断。安装包已复制到本地磁盘并复核 SHA-256。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
