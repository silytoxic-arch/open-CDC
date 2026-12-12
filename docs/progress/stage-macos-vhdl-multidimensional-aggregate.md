# macOS 多维 VHDL 聚合

以 `038e34f` 为基线，将 Strict CDC 更新到策略 200。多维聚合先核对各子聚合的范围，再保留所有已解析的维度和位序。常量与动态表达式使用同一份数组形状。只有相应维度的长度都合适时才允许数组转换，即使转换前后的总位数相同。空外维可以保留已知的内维范围。 [IEEE 1076-2019 多维聚合](https://www.0x04.net/~mwk/vstd/ieee-1076-2019.pdf#page=168) · [数组转换](https://www.0x04.net/~mwk/vstd/ieee-1076-2019.pdf#page=171)

## 最小复现

| 设计 | 策略 199 | 策略 200 |
|---|---|---|
| 无约束二维常量，内维从子聚合推导为 `7 to 8` | 误将内维视为空，关闭本应启用的跨域，退出 0 | 保留范围与元素值，退出 5 并报告 `CDC-002` |
| 带动态数据的二维聚合传给读取 `'length(2)` 和 `(2,7)` 的函数 | 丢失内维，报告属性及索引错误 | 保留动态值的连接，退出 5 并报告真实跨域 |
| 子聚合分别使用 `7 to 8` 和 `8 to 9`，或具有不同长度 | 接受无效聚合，退出 0 | 退出 1，指出冲突子聚合及第一次关联 |
| 把同为四位的 `1 × 4` 数组值转成 `2 × 2` | 继续分析无效转换 | 退出 1，指出长度不同的维度 |

回归还核对了三维常量的非零下界和元素读取、已知内维的零长度外维、跨域被正确关闭的对照，以及同长度不同边界的子聚合。空数组的内维范围无法完整确定时，分析报告诊断。

## Microwatt UART 对照

Microwatt 固定到 `f341bed306a9a7281bf65200df8cc1f0a002617d`，许可证为 CC BY 4.0。Arty A7-100 JTAG 配置使用 `toplevel`、`xc7a100ticsg324-1L`、LiteDRAM、LiteEth 和 16550 UART，保留原始 `arty_a7.xdc` 和补充的 `mw_jtag.sdc`。

在副本的 `soc.vhdl` 中，两路 UART 各把原写入字节的位 7 到 0 放入一个二维动态聚合。外维为 `5 to 6`，内维为 `4 to 7`，均由具名选择推导。局部函数读取内维长度与各元素，并按原位序拼出写入字节。UART 端口及厂商模型采用原来的宽度。 [Microwatt 许可证](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/LICENSE) · [板卡配置](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/microwatt.core#L342) · [UART 接线](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/soc.vhdl#L882)

策略 199 在函数中报告维度和索引错误，退出 1。策略 200 恢复分析，两个 UART 的 IR 都恢复到原来的 `wb_dat_i(...dat[7:0])` 接线。变体取得与正确接线版相同的 RTL 统计和严格验收阻断项。172 条跨域逐条匹配指纹、端点、时钟对和规则命中。

用上一版 DMG 中策略 199 的 CLI 对照 109 个固定工程。两版的诊断、时钟分析、跨域路径、建议 SDC 和严格验收结论均一致，未驱动诊断均为 1,352 条。SystemVerilog 和 VHDL 原始语料脚本分别完成 65 和 49 项检查，均退出 0。

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误，复用已验证的离线 slang 归档。

997 项 CTest 全部通过。DMG 通过镜像校验、应用签名检查、arm64 架构及系统 Tcl 链接检查，最低部署目标为 macOS 15.0。包内 CLI 和 Cocoa 桌面应用均让关闭跨域的对照通过，并拦截由正确推导的二维聚合启用的真实跨域。安装包复制到本地后复核了 SHA-256。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
