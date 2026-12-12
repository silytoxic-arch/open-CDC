# macOS 动态读取的位依赖

以 `8f6eaa3` 为基线，将 Strict CDC 更新到策略 204。对 VHDL 和 SystemVerilog 的 `DynSelect`，每个输出位只追踪可能供给该位的数据位置及下标表达式。范围方向、部分越界填充和向量选取的起点调整与固定下标的规则一致。由下标的二进制编码范围可证明某输出位始终无法获得数据时，报告 `CDC-INDEX-OUT-OF-RANGE`。

部分运行时地址越界时，有效地址仍参与依赖分析。下标只有部分位已知时，候选仍按类型的完整编码范围保守估算。例如用常量零扩宽一位运行时地址后，当前仍可能追踪由扩宽类型表示的其他地址。宽结果和大规模读取的上游宽组合逻辑仍可使用有界汇总。时钟经动态读取且下标未知时，继续需要独立的时序依据。

## 最小复现

| 用例 | 策略 204 |
|---|---|
| VHDL 多维读取只采样两位元素中的同域位 | 退出 0 |
| 同一读取采样跨域位 | 保留真实 A 到 B 路径 |
| 升序 SystemVerilog 打包切片使用窄无符号下标 | 只追踪可达的数据位，同域位通过 |
| 降序 SystemVerilog 切片可能部分越界 | 填充位与有效重叠位分开追踪 |
| 下标来自 A 域，被读数据来自 B 域 | 保留下标引入的跨域 |
| 从 8,192 个两位元素中读取并采样同域位 | 退出 0 |
| 下标的编码范围与数组范围完全不相交 | 报告位置，严格验收拦截 |

底层单测覆盖 648 种读取形状。对每种形状，逐一枚举下标所有二进制值，并将逐位候选集与固定读取结果核对。

与策略 203 对照，四个安全用例由各报告一条跨域变为通过，四个真实跨域用例仍各报告一条。始终越界的用例仍被严格验收拦截，阻断原因变为 `out-of-range-indexed-reads`。

## 固定工程差异

用上一版 DMG 复跑 109 个固定工程配置。严格验收通过与否完全一致，未驱动依赖诊断均为 1,352 条，建议 SDC 一致。51 个配置的 CDC 详情发生变化，只有两套 Microwatt Arty 配置和 ao486 MiSTer 的汇总及阻断项计数随之变化。

- Microwatt 使用 CC BY 4.0 提交 `f341bed306a9a7281bf65200df8cc1f0a002617d` 的 Arty A7-100 配置，器件为 `xc7a100ticsg324-1L`，顶层为 `toplevel`。使用原始 `arty_a7.xdc`，JTAG 对照另外加载 `mw_jtag.sdc`。两套配置均从 172 条收窄至 86 条跨域，其中 75 条识别为已同步。按源、目的、时钟对和引脚逐条核对，各移除的 86 条路径都从 `dtm.request` 发出并经过 Wishbone 仲裁器。调试主机把 DMI 写入信号连到 `we` 和 `dat`，地址和周期来自时钟进程中的寄存器或状态。仲裁器读取整条主机记录后，各字段继续追踪对应的输入位。原先从 `dtm.request` 到 `wb_sio_out.cyc` 的路径消失，进入 `wb_req.we` 和 `wb_req.dat` 的跨域仍存在。JTAG 配置仍报告 10 条违规路径和 62 条协议未验证路径。 [调试主机](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/wishbone_debug_master.vhdl#L120) · [Wishbone 仲裁](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/wishbone_arbiter.vhdl#L37)
- ao486 MiSTer 使用提交 `628ddbcb101f836812981b06367b5080161fad4f` 的 `ao486.qpf`，顶层 `sys_top`，Cyclone V `5CSEBA6U23I7`，保留原始 `ao486.sdc` 和 `sys/sys_top.sdc`。两版的 1,579 条路径按端点、时钟对和引脚逐条匹配。VGA 调色板地址的六条路径改为受同步限定信号控制的数据路径，已同步计数从 269 到 275。严格验收仍将这六条列为协议未验证。 [VGA 调色板查表](https://github.com/MiSTer-devel/ao486_MiSTer/blob/628ddbcb101f836812981b06367b5080161fad4f/rtl/soc/vga.v#L1374)
- Taxi 的 `cc70b270b910d369ab1ad7b3855e76399fd461f1` 配置使用 ADM PCIE 9V3 板卡、顶层 `fpga`、`xcvu3p-ffvc1517-2-i` 以及原 Makefile 的 XDC 与 Tcl。PTP AXI-Lite 模块采用 CERN-OHL-S-2.0。区分可达读取位后，六条 PTP 确认路径去掉了此前由候选位混合产生的 `CDC-005`，仍保留 `CDC-010`。工程仍有 603 条跨域。 [板卡配置](https://github.com/fpganinja/taxi/blob/cc70b270b910d369ab1ad7b3855e76399fd461f1/src/cndm/board/ADM_PCIE_9V3/fpga/fpga/Makefile) · [PTP 确认同步](https://github.com/fpganinja/taxi/blob/cc70b270b910d369ab1ad7b3855e76399fd461f1/src/ptp/rtl/taxi_ptp_td_phc_axil.sv#L170)
- PULP AXI 异步 FIFO 对照中的 52 条路径保留相同端点和时钟对，其中 20 条按实际数据位更新指纹。龙芯 Chiplab 的 138 条路径也保留相同端点和时钟对，其中 7 条更新指纹。Corundum ZCU106 PCIe 的 215 条路径总数保持一致，两版在本轮对照中的 CDC 路径分析阶段均约为 5 秒。 [AXI FIFO 读取](https://github.com/pulp-platform/common_cells/blob/c27bce39ebb2e6bae52f60960814a2afca7bd4cb/src/cdc_fifo_gray.sv#L253) · [Corundum 板卡配置](https://github.com/corundum/corundum/blob/1ca0151b97af85aa5dd306d74b6bcec65904d2ce/fpga/mqnic/ZCU106/fpga_pcie/fpga/Makefile)

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误，复用离线 slang 归档。

998 项 CTest 全部通过。DMG 通过镜像校验、应用签名、arm64 架构和系统 Tcl 链接检查。包内 CLI 和 Cocoa 应用均通过同域用例并拦截真实跨域用例。最低部署目标为 macOS 15.0。复制到本机后复核了 SHA-256。

原始工程脚本按独立复核结果更新 ao486 和两套 Microwatt 配置的三条断言。更新脚本时首轮 VHDL 检查中断，随后从头复跑。最终 SystemVerilog 和 VHDL 脚本分别通过 65 项和 49 项检查，均退出 0。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
