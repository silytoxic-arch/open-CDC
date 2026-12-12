# macOS 动态写入的位依赖

以 `e5331c1` 为基线，将 Strict CDC 更新到策略 203。VHDL 和 SystemVerilog 共用的 `DynInsert` 中间表示按输出位追踪实际可能写入该位的数据和写入地址。重叠切片保留能覆盖输出位的所有数据来源。实例连线能证明写入地址时，已覆盖的位从写入数据追踪，其他位继续从原值追踪。

宽存储的整体写入保留原有的依赖汇总和分析上限。直接采样宽写入结果中的单个位时，按采样位追踪。越界地址沿用现有 IR 写入语义。独立的多位运行时读取仍使用保守依赖，采样其中的同域位也可能报告来自同一元素其他位的跨域。

## 最小复现

| 设计 | 策略 203 |
|---|---|
| VHDL 二维数组写入两位数据，仅采样同域位 | 退出 0 |
| 同一设计采样携带跨域数据的位 | 报告 A 到 B 的实际跨域 |
| SystemVerilog 的 `word[address +: 2]` 写入重叠切片 | 中间位保留两个可能的数据位置，首尾位只追踪能覆盖该位置的一个数据位 |
| 从 8,192 位宽存储中采样单个同域位 | 退出 0 |
| 子实例的写入地址由父层固定 | 已写入位和保留位沿实际连接追踪。完全越界地址保留原值 |

用两版安装包内的 CLI 对照九个定向用例，六个安全用例从各报告一条跨域变为通过，另外三个用例各保留一条真实跨域。固定地址的时钟对照中，实际写入位由 B 域驱动，未覆盖与完全越界的对照继续由 A 域驱动。

## 固定工程差异

用上一版 DMG 内的策略 202 CLI 对照 109 个固定工程配置。严格验收结论全部一致，两版各有 1,352 条未驱动诊断。14 个配置的差异集中在 CDC 报告字段，建议 SDC 与其他对照字段一致。

- 龙芯 Chiplab 使用提交 `810be643c83a47c26c7f06de2c3be652c9f44f73` 和 open-la500 提交 `9f42fa69b7210693ba3aa663fce33a78de3824b8`，许可证为 Mulan PSL v2。配置为 Vivado 2023.2 的 `soc_top`，器件为 `xc7a200tfbg676-2`，使用原始 `soc_up.xdc`。138 条路径的源、目的、时钟对及引脚一致。16 条以太网相关跨域的位宽及指纹更新，其中 `ccnt` 到发送 FIFO `csmem` 的路径从 86 位缩到 8 位。另有路径解释和无时钟连接的详情变化，各项验收阻断数一致。 [项目配置](https://github.com/loongson-community/chiplab/blob/810be643c83a47c26c7f06de2c3be652c9f44f73/fpga/loongson/2023.2/system_run.xpr) · [FIFO 写入](https://github.com/loongson-community/chiplab/blob/810be643c83a47c26c7f06de2c3be652c9f44f73/IP/MAC/tfifo.v#L366)
- ao486 MiSTer 使用提交 `628ddbcb101f836812981b06367b5080161fad4f` 的 `ao486.qpf`，顶层为 `sys_top`，器件为 Cyclone V `5CSEBA6U23I7`，保留原始 `ao486.sdc` 和 `sys/sys_top.sdc`。语料仅使用原工程，RTL 与 MiSTer 框架各按上游许可使用。两路 UART FIFO 各有一条 `CDC-003` 路径从 176 位收窄到 128 位，跨域总数仍为 1,579。 [UART FIFO 写入](https://github.com/MiSTer-devel/ao486_MiSTer/blob/628ddbcb101f836812981b06367b5080161fad4f/rtl/soc/uart/gh_fifo_async16_rcsr_wf.vhd#L102)
- Ibex Demo System 使用 Apache-2.0 提交 `d37beb753e19482eb054aefac73a27289bf72e47` 的 FuseSoC `synth` 目标，顶层为 `top_artya7`，器件为 `xc7a35tcsg324-1`，使用原始 `data/pins_artya7.xdc`。调试模块写入同步 FIFO 和程序缓冲区的两条路径更新指纹，位宽与 `CDC-010` 结果一致。 [Arty A7 工程](https://github.com/lowRISC/ibex-demo-system/blob/d37beb753e19482eb054aefac73a27289bf72e47/ibex_demo_system.core#L162) · [程序缓冲区写入](https://github.com/lowRISC/ibex-demo-system/blob/d37beb753e19482eb054aefac73a27289bf72e47/vendor/pulp_riscv_dbg/src/dm_csrs.sv#L436)
- NEORV32 和 10 套 SURF 以太网配置的无时钟连接清单调整了顺序或内部节点编号。按命名端点、引脚、缺失时钟类型和源码位置复核后，两版清单一致。Chiplab 的同类清单也通过此项复核。

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误，并复用本机的离线 slang 归档。

997 项 CTest 全部通过，包括 8,192 位存储的整体追踪仍合并为一个使用记录。包内 CLI 和 Cocoa 应用均通过同域用例并拦截跨域用例。DMG 通过镜像校验、应用签名、arm64 架构和系统 Tcl 链接检查。最低部署目标为 macOS 15.0，复制到本机后复核了 SHA-256。

SystemVerilog 和 VHDL 原始语料脚本分别通过 65 项和 49 项检查，均退出 0。Cam2DVI 原工程直接分析和导入后重开都通过，核对了 20 个时钟和 7,006 个已解析寄存器。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
