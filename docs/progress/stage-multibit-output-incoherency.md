# 逐位同步后的顶层多位读取

基线为 PR #14 的 `ab42d3a5cea4c42a3db256aec17edfd1933a6717`，版本 0.96.1，Strict CDC 策略版本 2。

## 独立参考

两位源值从 `01` 合法切换到 `10`，各位经过独立的两级同步链后在顶层校验。故障实例将其中一条链的第一次采样延迟一个目的时钟周期。Icarus Verilog 13.0 仿真在 71 ns 观察到错误标志，91 ns 恢复。对照实例在这两个采样点的标志均为 0。该实验注入数字采样偏差。

```sh
iverilog -g2012 -s vector_output_tb -o /tmp/opencdc-multibit-output.vvp \
  tests/reference/multibit-output/vector_output.v tests/reference/multibit-output/vector_output_tb.v
vvp /tmp/opencdc-multibit-output.vvp
```

## 分析范围

候选把同步链末级追溯到同一源字的具体位，覆盖整向量路径和分开的单比特路径。一个输出位在同一组合求值中同时读取多个源位时，CDC-008 报告潜在风险并记录输出位置和所经过的寄存器级数。传播沿用 `reconvergenceDepth` 限制，直接组合输出的深度为 0。多个条件先按相对时钟周期对齐，再检查是否可以同时成立。同步复位可以覆盖同步链某级的输入，分析按该级采样时刻应用复位条件。

两位分别连接到不同输出位、只在互斥分支读取、或仅重复采样同一个源位的情况保留原判定。已识别的 Gray 和独立翻转同步器沿用原规则。无法识别具体源位或无法完成联合读取分析时，路径仍可能需要审查。配置深度之外和外部接收者的组合超出输出判定范围。

## 严格验收对照

| 参考用例 | 基线 CDC-008 | 候选 CDC-008 |
|---|---|---|
| 独立单比特链在输出计算奇偶校验 | 两条待审查 | 两条潜在风险 |
| 一个向量同步路径在输出计算奇偶校验 | 一条待审查 | 一条潜在风险 |
| 经一级流水后联合读取，检查深度为 1 | 两条待审查 | 两条潜在风险 |
| 同一流水组合，检查深度为 0 | 两条待审查 | 两条待审查 |
| 独立输出位、互斥多路选择、由互斥同步复位控制的流水输出 | 两条待审查 | 两条待审查 |
| 32 位同步向量经动态索引只取一位 | 一条待审查 | 一条待审查 |
| 目的域寄存器采样校验结果 | 潜在风险 | 潜在风险 |

表内配置的严格验收前后均退出 5。新增用例还核对了 Gray 编码输出，以及有另一个源位存在时重复采样同一个源位的情况。重复采样仍由 CDC-005 报告发散后会合。

## 实测结果

macOS Apple Silicon 的 Debug CLI 通过 719/719 项 CTest，Release Qt 通过 733/733 项。变更的 CDC 和规则代码启用 ASan/UBSan 后通过完整严格验收脚本。真实工程语料通过 60 个 Verilog/SystemVerilog 配置和 49 个 VHDL 配置。Arria V RX 仍报告 4 条独立恢复时钟路径。

对照 107 个固定工程配置，其中 105 个产生 CDC 数据。常规退出码、诊断、阶段状态与详情、时钟、路径及完整 CDC 数据均与基线一致。参考用例单独验证新增判定。

从只读挂载的 macOS arm64 DMG 运行随包 CLI 的完整严格验收脚本。Cocoa GUI 显示参考用例的两条 CDC-008 风险并定位到源代码。通过映像、应用签名完整性及随包规则文档一致性校验。DMG 的 SHA-256 为 `76a6f1def0738730b7e4de44fbc1da443f5ef68205765f99f16555f224813684`。

## 复现入口

```sh
ctest --test-dir build/macos-cli -R 'CDC-008|cli.strict_cdc_check' --output-on-failure
ctest --test-dir build/macos-cli --output-on-failure --no-tests=error --parallel 5
ctest --test-dir build/macos-gui --output-on-failure --no-tests=error --parallel 4
bash tools/ci/sv-corpus.sh build/macos-gui/bin build/corpus-sv
bash tools/ci/vhdl-corpus.sh build/macos-gui/bin build/corpus-vhdl
```
