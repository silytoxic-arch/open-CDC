# macOS 混合语言 Verilog 输入默认值

以 `93a852c` 为基线，将 Strict CDC 更新到策略 194。VHDL 实例化 Verilog 时，整体省略或全部位显式接为 `open` 的输入优先使用 VHDL 组件声明中的默认值，求值使用组件的泛型作用域。没有适用的组件默认值时，整体省略的输入使用 Verilog 包装实例在对应参数配置中展开的默认值。跨语言绑定保留宽度匹配的 Verilog 常量接线。宽度为零的切片不占用输入位。没有适用组件默认值的显式 `open` 与 Verilog 的显式空命名连接对应。部分关联占用所选位，其余位保持未知。 [IEEE 1076-2019 端口默认值](https://www.0x04.net/~mwk/vstd/ieee-1076-2019.pdf#page=112) · [IEEE 1800-2017 输入默认值](https://fpga.mit.edu/6205/_static/F25/documentation/1800-2017.pdf#page=706) · [显式空命名连接](https://fpga.mit.edu/6205/_static/F25/documentation/1800-2017.pdf#page=712)

slang 适配层也复用固定大小数组和结构的现有布局，将求值后的复合常量转换为信号位。常量函数返回的二值和四态数据保留原位序和值。

## 最小复现

Verilog 子模块的默认使能为零。状态寄存器使用时钟 A，VHDL 父模块用时钟 B 采样子模块输出。基线漏接默认值，报告未驱动输入和一条跨域。策略 194 的直接混合实例与等价原生 SystemVerilog 项目均通过。直接实例显式 `open` 继续报告未驱动输入和跨域。显式置一保留从 `top.u.state` 到 `top.sample` 的 `CDC-002`。

| 夹具 | 策略 193 | 策略 194 |
|---|---|---|
| 省略默认值为零的输入 | 退出 3，未驱动且存在跨域 | 退出 0，绑定默认值 |
| 显式 `open` | 退出 3，未驱动且存在跨域 | 退出 3，保留开路和诊断 |
| 显式输入为一 | 退出 5，存在 `CDC-002` | 退出 5，保留同一条跨域 |
| 常量函数返回零值非打包数组 | 原生和混合项目均退出 3 | 原生和混合项目均退出 0 |

回归还检查同一个父模块中的两个参数配置分别绑定 `3'b100` 和 `2'b00`，并核对空切片、部分关联、显式零覆盖和默认值中的 X 位。部分关联与显式 X 默认值均保留需要核查的跨域。常量函数返回 `2'b10` 的独立用例核对了非打包数组的位序与发射端。

组件实例另行声明为一的输入默认值时，整体省略和整端口 `open` 均退出 5 并报告同一条 `CDC-002`。固定回归也检查多个分片完整接为 `open`、使用显式泛型计算组件默认值，以及显式接零后通过严格验收。

## 固定工程

Microwatt 混合语言夹具固定到 `f341bed306a9a7281bf65200df8cc1f0a002617d`，使用 CC BY 4.0 许可证。Arty A7-100 JTAG 配置顶层为 `toplevel`，器件为 `xc7a100ticsg324-1L`，启用 LiteDRAM、LiteEth 和 16550 UART。夹具使用原始 `arty_a7.xdc` 和补充的 `mw_jtag.sdc`，包含 VHDL 实例化 Verilog `uart_top` 的接线。 [Microwatt 许可证](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/LICENSE) · [A7-100 配置](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/microwatt.core#L342) · [UART 接线](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/soc.vhdl#L882)

以此前 DMG 内的策略 193 CLI 对照 109 个固定工程配置。诊断、时钟分析、跨域路径、建议 SDC 和验收结论均一致，两版各有 1,352 条未驱动诊断。SystemVerilog 和 VHDL 原始语料脚本均退出 0，分别完成 65 和 49 项检查。Microwatt Arty JTAG 工程报告 172 条跨域路径，其中 100 条已同步。

## 本机构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误，使用上一轮验证过的 slang 源码归档。完整 CTest 和 CPack 的中间产物放在临时 RAM 卷。安装包先在 RAM 卷内完成冒烟验证，再复制到本地磁盘。

完整 CTest 通过 997 项。DMG 通过镜像完整性、SHA-256、应用签名、arm64 架构与系统 Tcl 链接检查。CLI 和原生桌面应用均通过 Verilog 默认值正例，并对由 VHDL 组件泛型启用的真实跨域报告一条阻断。包内 CLI 与测试二进制逐字节一致。最低部署目标为 macOS 15.0。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
GIT_ALLOW_PROTOCOL=file bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
GIT_ALLOW_PROTOCOL=file bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
