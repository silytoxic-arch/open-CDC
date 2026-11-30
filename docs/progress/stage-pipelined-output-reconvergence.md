# 含流水寄存器的顶层输出重汇聚

基线为 PR #13 的 `2ee90322ebd2bfa6d787a8c06bc4d4655933a3a8`，版本 0.96.1。候选沿用 CDC-005 和 Strict CDC 策略版本 2。

## 独立故障注入

参考用例对同一源电平使用两条独立的两级同步链。Icarus Verilog 13.0 仿真将其中一条链的第一次采样延后一个目的时钟周期。无流水时，异或输出在 71 ns 为 1，91 ns 恢复。加一级目的域流水寄存器后，同一错误在 91 ns 出现，111 ns 恢复。两个对照实例的异或值均为 0。这是采样周期偏差的数字仿真。

```sh
iverilog -g2012 -s rejoin_tb -o /tmp/opencdc-output-reconvergence.vvp \
  tests/reference/output-reconvergence/rejoin.v tests/reference/output-reconvergence/rejoin_tb.v
vvp /tmp/opencdc-output-reconvergence.vvp
```

| 顶层用例 | 重汇聚深度配置 | 基线严格退出 | 候选严格退出 | CDC-005 |
|---|---:|---:|---:|---|
| 一级流水后的异或 | 0 | 0 | 0 | 超出配置范围 |
| 一级流水后的异或 | 1 | 0 | 5 | 两条路径在顶层输出会合 |
| 一条分支经过两级流水的异或 | 1 | 0 | 0 | 超出配置范围 |
| 一条分支经过两级流水的异或 | 2 | 0 | 5 | 两条路径在顶层输出会合 |
| 一条分支经过三级流水并与另一分支共用打包寄存器 | 2 | 0 | 0 | 超出配置范围 |
| 一条分支经过三级流水并与另一分支共用打包寄存器 | 3 | 0 | 5 | 两条路径在顶层输出会合 |
| 流水后按条件二选一 | 2 | 0 | 0 | 无会合 |
| 流水后各驱动一个输出位 | 2 | 0 | 0 | 无会合 |

## 判定边界

直接组合输出的深度为 0。每经过一级目的域寄存器，输出检查增加一级深度。输出传播按层应用，避免遍历顺序让同一轮前进两级。已有会合位在输出传播时停止，同一打包寄存器内的其他位仍可到达后续输出。输出检查沿用位级组合条件和同一目的域要求。内部寄存器沿用基线分析。

单独把输出传播改回即时更新的实验版本在深度 2 就误报三级打包用例。正式候选在深度 2 通过，在深度 3 才报告两条路径。

深度之外的寄存器、不同目的域的组合和外部接收电路仍需独立分析。

## 实测结果

- macOS Apple Silicon 的 Debug CLI 通过 718/718 项 CTest，Release Qt 通过 732/732 项。改动的 CDC 和规则代码启用 ASan/UBSan 后通过完整严格验收脚本。真实工程语料通过 60 个 Verilog/SystemVerilog 配置和 49 个 VHDL 配置。Arria V RX 回归保留 4 条独立恢复时钟路径。
- 基线与候选逐项比较了 107 个固定工程配置，其中 105 个产出 CDC 数据。普通退出码、时钟、诊断及路径标识、时钟对和端点在全部配置中一致。106 个配置的完整 CDC 数据一致，包括 SURF 的互斥 AXI 状态回读。
- Open Logic 的 `olo_base_cc_pulse` 是唯一改变 CDC 数据的配置。两位 `Out_Pulse` 分别对同步后的事件电平和复位控制的上一拍电平作异或。事件同步链与复位握手的确认链各报告一条潜在风险，顶层会合深度为 2。普通退出码仍为 0，严格退出码仍为 5。这个案例记录了结构上的重汇聚，复位协议是否允许接收方观察到错误脉冲有待验证。[固定 Open Logic 输入](https://github.com/open-logic/open-logic/blob/d9f123aae1c6022288782668067311f9794da0a2/src/base/vhdl/olo_base_cc_pulse.vhd#L99-L126)
- 从只读挂载的 macOS arm64 DMG 运行随包 CLI 的完整严格验收脚本和 Cocoa GUI 烟测。GUI 显示一级流水用例的两条 CDC-005 风险，并能定位到源码。磁盘映像与应用签名完整性校验通过。DMG 的 SHA-256 为 `49290df301d3e8b1efb4506fbabcbf2673d998ac96098af244b8122ed04df3ef`。

## 复现入口

```sh
ctest --test-dir build/macos-cli -R 'CDC-005|cli.strict_cdc_check' --output-on-failure
ctest --test-dir build/macos-cli --output-on-failure --no-tests=error --parallel 5
ctest --test-dir build/macos-gui --output-on-failure --no-tests=error --parallel 4
bash tools/ci/sv-corpus.sh build/macos-gui/bin build/corpus-sv
bash tools/ci/vhdl-corpus.sh build/macos-gui/bin build/corpus-vhdl
```
