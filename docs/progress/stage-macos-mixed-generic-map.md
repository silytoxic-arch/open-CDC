# macOS 混合语言泛型关联

以 `89a975e` 为基线，将 Strict CDC 更新到策略 196。VHDL 实例化 Verilog 时，组件泛型先根据 VHDL 声明顺序和类型求值，再以同名参数传递。省略和 `open` 都使用组件声明的默认值，后面的默认表达式可以引用前面的泛型。输入端口默认值复用同一个泛型作用域。直接实例使用 Slang 提供的参数声明顺序消解位置关联，`open` 占据当前位置并保留对应参数默认值。包装模块通过参数名应用覆盖。 [IEEE 1076-2019 关联规则](https://www.0x04.net/~mwk/vstd/ieee-1076-2019.pdf#page=112) · [泛型映射](https://www.0x04.net/~mwk/vstd/ieee-1076-2019.pdf#page=114)

原有内建厂商模型的默认值和聚合实参处理继续由对应模型决定。直接实例缺少 VHDL 类型声明时，分析器按整参数绑定。无法解析的部分关联会进入严格验收的覆盖缺口。重复关联、位置关联出现在具名关联之后、未知参数和必需组件泛型缺值都在关联位置报告。

## 最小复现

Verilog 子模块仅在 `DEPTH=3`、`ENABLE=1` 且 `SPARE=0` 时把 A 域寄存器连接到 B 域采样器。基线把位置泛型错传给其他参数，以下测试均错误通过。策略 196 还原正确参数并报告从 `top.u.state` 到 `top.sample` 的 `CDC-002`。

| VHDL 关联 | 策略 195 取得的值 | 策略 196 |
|---|---|---|
| 组件先声明 `ENABLE`，配置 `generic map (1)` | `DEPTH=1, ENABLE=0` | 退出 5，报告真实跨域 |
| 组件的 `ENABLE` 默认值为 1，省略或显式 `open` | `DEPTH=3, ENABLE=0` | 退出 5，报告真实跨域 |
| 直接实例使用 `generic map (3, SPARE => 0, ENABLE => 1)` | `ENABLE=0, SPARE=1` | 退出 5，报告真实跨域 |
| 直接实例使用 `generic map (open, 1)` | `DEPTH=1, ENABLE=0` | 退出 5，报告真实跨域 |

回归还核对了组件的位类型实参、依赖前序泛型的默认值、显式禁用、直接实例保持 Verilog 默认值、重复关联、错误次序、没有对应外部参数的组件泛型和无默认值的组件泛型。

## Microwatt UART 对照

使用固定到 `f341bed306a9a7281bf65200df8cc1f0a002617d` 的 Microwatt，许可证为 CC BY 4.0。Arty A7-100 JTAG 配置使用 `toplevel`、`xc7a100ticsg324-1L`、LiteDRAM、LiteEth 和 16550 UART，保留原始 `arty_a7.xdc` 和补充的 `mw_jtag.sdc`。实验副本在 `soc.vhdl` 的 `uart_top` 组件上按 `debug`、`SIM` 顺序声明泛型，分别用 `(debug => 1, SIM => 0)` 和 `(1, open)` 应用等价关联。Verilog 的参数声明按 `SIM`、`debug` 排列。 [Microwatt 许可证](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/LICENSE) · [板卡配置](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/microwatt.core#L342) · [UART 接线](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/soc.vhdl#L882)

策略 195 把位置实参的 `1` 传给了 `SIM`，使 `uart_regs` 和 `uart_transmitter` 均按 `SIM=1` 展开。策略 196 的位置关联传给两个模块的值都为 `SIM=0`。其 RTL 统计、172 条跨域的指纹、端点、时钟对、规则命中及验收阻断项都匹配具名关联的对照。

用上一版 DMG 中策略 195 的 CLI 对照 109 个固定工程配置。两版诊断、时钟分析、跨域路径、建议 SDC 和验收结论均一致，未驱动诊断均为 1,352 条。磁盘空间恢复后，核对从已验证的 31 个工程之后继续并完成。SystemVerilog 和 VHDL 原始语料脚本分别完成 65 和 49 项检查，均退出 0。

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，复用已验证的离线 slang 归档。完整 CTest 通过 997 项。

DMG 在临时 RAM 卷通过镜像完整性、应用签名、arm64 架构和系统 Tcl 链接检查，最低部署目标为 macOS 15.0。包内 CLI 和 Cocoa 桌面应用都让显式禁用用例通过，并对直接实例位置 `open` 后仍启用的真实跨域给出一条阻断。安装包复制到本地磁盘后复核 SHA-256 成功。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
