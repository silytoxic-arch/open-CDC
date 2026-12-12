# macOS 多维 VHDL 动态写入

以 `3791334` 为基线，将 Strict CDC 更新到策略 202。支持真多维数组和嵌套数组的运行时元素写入，涵盖信号、变量与元素的静态字段或切片。固定下标缩小候选位，各运行时下标按自身范围检查后再合成写入地址。某一维越界时，中间表示不会把地址折到相邻元素。固定下标越界报告实际位置，无法建模的四态选择器阻断验收。 [IEEE 1076-2019 索引名](https://www.0x04.net/~mwk/vstd/ieee-1076-2019.pdf#page=144)

## 最小复现

行取 `4 to 5`，列取 `-2 downto -3`。A 域寄存器提供写入数据，B 域生成下标并采样。旧版跳过真多维数组的运行时写入，报告未建模构造，未能追踪其中的跨域。

| 写入和读取 | 策略 202 |
|---|---|
| 写 `matrix(row,-3)`，读 `matrix(4,-2)` | 写入列之外的数据保持原依赖，退出 0 |
| 写 `matrix(4,col)`，读 `matrix(5,-3)` | 写入行之外的数据保持原依赖，退出 0 |
| 写 `matrix(row,-3)`，读 `matrix(4,-3)` | 变量和信号写入均检出实际跨域，退出 3 |
| 写 `matrix(row,col)` 或嵌套的 `matrix(row)(col)` | 各轴先独立检查上下界，再生成写入地址 |
| 写 `matrix(row,4,col)` | 三维数组保留固定中间维和实际跨域 |
| 写记录元素的 `.upper` | 仅 `.upper` 引入写入数据的依赖 |
| 写 `matrix(row,-4)` | 指出第二维越界，退出 1 |

另对二维、嵌套和三维用例穷举行列端口的各 64 种编码，核对中间表示中的最终地址与更新后数据。有效地址只改变对应元素，非法编码保留原值。静态切片对照分别采样切片内外的数据位，结果为 1 条和 0 条跨域。多位元素的动态写入沿用 `DynInsert` 的保守数据依赖。两位元素对照中，仅采样同域位仍可能因写入另一个位而报告跨域。

## Microwatt UART 对照

Microwatt 固定到 `f341bed306a9a7281bf65200df8cc1f0a002617d`，许可证为 CC BY 4.0。Arty A7-100 JTAG 配置使用 `toplevel`、`xc7a100ticsg324-1L`、LiteDRAM、LiteEth 和 16550 UART，保留原始 `arty_a7.xdc` 和补充的 `mw_jtag.sdc`。

在副本的 `soc.vhdl` 中，两路 UART 各在一个二维聚合的副本上执行动态写入。Wishbone 地址低位选择 `5 to 6` 中的一行，局部函数将原数据位 7 写入第 4 列，并读取同一元素。该列原本也保存数据位 7，相邻列保存不同的位作为对照。 [Microwatt 许可证](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/LICENSE) · [板卡配置](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/microwatt.core#L342) · [UART 接线](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/soc.vhdl#L882)

新版中间表示的两路 `DynInsert` 都只接各自总线的位 7，后续读取使用写入结果。诊断移除了该写入的 `IR-UNSUPPORTED-TARGET`，未建模项从 2 降至 1。172 条跨域逐条匹配指纹、端点、时钟和规则命中。两版均因该工程原有问题退出 3。

## 固定工程差异

用上一版 DMG 的策略 201 CLI 对照 109 个固定工程配置。严格验收结论全部一致，未驱动依赖诊断均为 1,352 条，建议 SDC 一致。4 个配置的 RTL 字段发生变化，其中两套 Microwatt Arty 配置的跨域路径详情也发生变化。

- Atari800 MiSTer 为 `98d73fa3e349bd06c9a1ddf310c7a445b5c4dbdc` 的 `Atari800.qpf`，顶层为 `sys_top`，器件为 Cyclone V `5CSEBA6U23I7`，使用原有 `sys/sys_top.sdc`。按原版权声明使用本机语料。新增地址核验用于 `DS1305Redux` 的嵌套字节和位写入，RTL 净增 8 个单元，579 条跨域及其诊断一致。 [版权声明](https://github.com/MiSTer-devel/Atari800_MiSTer/blob/98d73fa3e349bd06c9a1ddf310c7a445b5c4dbdc/COPYRIGHT_NOTICE) · [写入源码](https://github.com/MiSTer-devel/Atari800_MiSTer/blob/98d73fa3e349bd06c9a1ddf310c7a445b5c4dbdc/rtl/common/a8core/ultime.vhdl#L121)
- Microwatt 的指令缓存和数据缓存有效位写入新增逐维地址核验。通用顶层使用 `top-generic.vhdl` 和语料的 `mw.sdc`，RTL 净增 26 个单元。两套 Arty 固定配置各净增 39 个单元，每套的 172 条跨域均保留相同指纹、时钟对、条件和规则结果。每套有 29 条路径的详情发生变化，抽查的差异是地址检查插入后组合单元编号顺移，节点类型和源码位置一致。 [指令缓存](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/icache.vhdl#L766) · [数据缓存](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/dcache.vhdl#L1493)

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误，并复用已验证的离线 slang 归档。

997 项 CTest 全部通过。DMG 通过镜像校验、应用签名、arm64 架构和系统 Tcl 链接检查。包内 CLI 和 Cocoa 应用均让同域用例通过，并阻断真实跨域写入。两种入口的最低部署目标均为 macOS 15.0，安装包复制到本机后复核了 SHA-256。

SystemVerilog 和 VHDL 原始语料脚本分别完成 65 项和 49 项检查，均退出 0。Cam2DVI 直接分析及工程重开均通过，核对了 20 个时钟和 7,006 个已解析寄存器。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
