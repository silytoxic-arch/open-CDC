# macOS 多维 VHDL 动态读取

以 `7150788` 为基线，将 Strict CDC 更新到策略 201。多维数组读取先用固定下标缩小候选元素，再依各动态维度的声明范围选择元素。中间表示保留范围的方向、非零边界和下标符号性。固定下标越界会报告源码位置。无法建模的选择器保留保守依赖并阻断严格验收。 [IEEE 1076-2019 索引名](https://www.0x04.net/~mwk/vstd/ieee-1076-2019.pdf#page=144)

## 最小复现

二维数组的行范围为 `4 to 5`，列范围为 `-2 downto -3`。只有 `(5,-3)` 来自 A 域，其余元素和两个运行时下标均来自 B 域。

| 读取 | 策略 201 |
|---|---|
| `matrix(row,-2)` | 仅选择同域列，严格验收退出 0 |
| `matrix(4,col)` | 仅选择同域行，严格验收退出 0 |
| `matrix(row,-3)`、`matrix(row,col)` | 保留 A 到 B 的跨域，严格验收退出 3 |
| `matrix(row,-4)` | 指出第二维越界，退出 1 |
| 三维数组 `matrix(row,4,col)` | 保留固定中间维和两侧运行时选择，检出真实跨域 |

策略 200 将二维运行时读取表示为整个数组的保守依赖，在固定同域列的最小用例上误报了 A 到 B 的路径。回归另外核对了无法建模的四态索引仍保留依赖和验收阻断项。

## Microwatt UART 对照

Microwatt 固定到 `f341bed306a9a7281bf65200df8cc1f0a002617d`，许可证为 CC BY 4.0。Arty A7-100 JTAG 配置使用 `toplevel`、`xc7a100ticsg324-1L`、LiteDRAM、LiteEth 和 16550 UART，保留原始 `arty_a7.xdc` 和补充的 `mw_jtag.sdc`。

在副本的 `soc.vhdl` 中，两路 UART 使用同一种二维聚合。Wishbone 地址低位选择 `5 to 6` 中的一行，局部函数固定读取第 4 列。该列的两行都存放原写入数据的位 7。相邻第 5 列分别存放位 6 和位 0，用于核对固定列不会引入无关的数据来源。低七位仍直接连接原写入总线。 [Microwatt 许可证](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/LICENSE) · [板卡配置](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/microwatt.core#L342) · [UART 接线](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/soc.vhdl#L882)

两路 UART 的中间表示均使用范围为 `5:6` 的单比特动态选择，两项数据输入均为各自原写入数据的位 7。相同工程在策略 200 和 201 下均有 172 条跨域，指纹、端点、时钟对、规则命中及验收阻断项一致。原工程仍因已有覆盖问题退出 3。

当前阶段覆盖读取。运行时越界沿用 IR 动态选择的未知值语义。包含多位元素的动态读取仍可能保留候选元素内多个位的保守依赖。动态四态枚举选择继续作为验收阻断项。

## SNES MiSTer 工程对照

使用固定提交 `3ac236af3013a4c96bdaf11b5a917a117f25dff6` 的 GPL-3.0 工程，配置为 `SNES.qpf` 中的 `SNES` 修订，顶层为 `sys_top`，器件为 Cyclone V `5CSEBA6U23I7`，约束为原有的 `SNES.sdc` 和 `sys/sys_top.sdc`。在 DSP、GSU、SCPU 和 SPPU 的中间表示中，10 个二维表读取的 opaque 单元替换为 17 个 `DynSelect` 单元，净增 7 个单元。部分 RTL 清单中自动生成的使能网络编号顺移。时钟分析、680 条跨域路径、建议约束、诊断和严格验收结论一致。 [SNES MiSTer](https://github.com/MiSTer-devel/SNES_MiSTer/tree/3ac236af3013a4c96bdaf11b5a917a117f25dff6) · [DSP 表读取](https://github.com/MiSTer-devel/SNES_MiSTer/blob/3ac236af3013a4c96bdaf11b5a917a117f25dff6/rtl/DSP.vhd#L347)

用上一版 DMG 的策略 200 CLI 对照 109 个固定工程配置。除 SNES MiSTer 的 RTL 字段外，其余对照字段一致。两版各有 1,352 条未驱动依赖诊断，严格验收结论全部一致。

SystemVerilog 原始语料共 65 项。整组首轮通过 64 项，Cam2DVI 子脚本因本机磁盘空间不足在写出报告时中断。无损压缩三份既有测试报告并逐字节核对后，单独重跑原 Cam2DVI 子脚本通过，确认 20 个时钟、7,006 个已解析寄存器及 4 个外部接收选通。VHDL 原始语料脚本完成 49 项检查并退出 0。

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误，并复用已验证的离线 slang 归档。

997 项 CTest 全部通过。DMG 镜像校验、应用签名、arm64 架构和系统 Tcl 链接检查均通过。CLI 和 Cocoa 桌面应用的最低部署目标均为 macOS 15.0。包内两种入口都通过了同域列用例，并阻断了读取跨域列的用例。安装包复制到本机后复核了 SHA-256。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/gowin-cam2dvi-netlists.sh "$build_dir/bin" \
    "$corpus_root/corpus-sv/gowin-cam2dvi-netlists" \
    "$corpus_root/corpus-sv/TangMega-138KPro-example"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
