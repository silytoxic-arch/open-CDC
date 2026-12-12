# macOS VHDL 聚合选择校验

以 `5471cf2` 为基线，将 Strict CDC 更新到策略 199。VHDL 数组和记录聚合检查每个目标元素的覆盖。重复索引、重叠范围和重复字段报告冲突位置及第一次关联的位置。`others` 必须单独出现在最后一项，记录聚合的 `others` 必须至少匹配一个字段。带多个选择的记录关联核对各字段的类型，具名字段之后不能使用位置关联。 [IEEE 1076-2019 聚合规则](https://www.0x04.net/~mwk/vstd/ieee-1076-2019.pdf#page=165) · [记录和数组聚合](https://www.0x04.net/~mwk/vstd/ieee-1076-2019.pdf#page=166)

数组聚合先解析完整范围并核对边界和大小，再填充元素。数组值关联到某个范围时，按该范围的顺序连接值中的元素。合法的单个空范围可生成零长度数组，保留原有起点、终点和方向。超出支持范围的聚合在展开前报告诊断。

## 最小复现

Verilog 子模块使用 VHDL 聚合传入的最高位控制从 `top.u.state` 到 `top.sample` 的跨域。原版会把后一个选择写到已经给值的元素，使能可能因此被错误关闭。

| 关联 | 策略 198 | 策略 199 |
|---|---|---|
| 先把索引 0 赋一，再把索引 0 赋零 | 退出 0 | 退出 1，指出前后两处选择 |
| `0 to 1` 和 `0 to 2` 两个范围重叠 | 退出 0 | 退出 1，指出重叠索引 |
| 记录字段重复，或位置关联跟在具名关联之后 | 退出 0 | 退出 1，指出无效关联 |
| 提前使用 `others`，或记录中无剩余字段 | 退出 0 | 退出 1，指出无效 `others` |
| 用 `(5 to 4 => '1')` 定义无约束数组常量 | 退出 1，误报无法推导范围 | 保留零长度和原范围，检测到受其属性控制的跨域 |

正例还覆盖了合法的混合顺序记录、单独的降序空子类型、数组值范围关联和不重叠的标量范围。负例包含过宽选择，在报错前无需分配其声明范围对应的元素。

## Microwatt UART 对照

使用固定到 `f341bed306a9a7281bf65200df8cc1f0a002617d` 的 Microwatt，许可证为 CC BY 4.0。Arty A7-100 JTAG 配置使用 `toplevel`、`xc7a100ticsg324-1L`、LiteDRAM、LiteEth 和 16550 UART，保留原始 `arty_a7.xdc` 和补充的 `mw_jtag.sdc`。从策略 198 的具名聚合变体出发，只在 UART0 的写入数据聚合末尾追加重复的 `0 => '0'`。 [Microwatt 许可证](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/LICENSE) · [板卡配置](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/microwatt.core#L342) · [UART 接线](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/soc.vhdl#L882)

策略 198 继续分析重复选择副本且未报告聚合错误。策略 199 退出 1，指出 UART0 同一端口表达式中的两处索引 0，验收报告记录分析错误及 CDC 结果不可用。未注入冲突的有效聚合版本与策略 198 的 RTL 统计和严格验收阻断项一致。172 条跨域路径的指纹、端点、时钟对和规则命中逐条一致。

使用上一版 DMG 内策略 198 的 CLI 对照 109 个固定工程。两版的诊断、时钟分析、跨域路径、建议 SDC 和验收结论均一致，未驱动诊断均为 1,352 条。SystemVerilog 和 VHDL 原始语料脚本分别完成 65 和 49 项检查，均退出 0。

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误，复用已验证的离线 slang 归档。

997 项 CTest 全部通过。DMG 通过镜像校验、应用签名检查、arm64 架构及系统 Tcl 链接验证，最低部署目标为 macOS 15.0。包内 CLI 和 Cocoa 桌面应用均让关闭跨域的对照通过，并拦截由合法数组值范围关联启用的真实跨域。安装包复制到本地磁盘后复核了 SHA-256。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
