# 0.96.1 候选里程碑：翻转同步器事件保真

基线为 [PR #6 的 26d784e](https://github.com/silytoxic-arch/open-CDC/commit/26d784edffd1d783c15faa93342c4779b221a114)。代码与回归提交为 `6348a58d222ddb07bdc17600a153183d578070db`。本分支延续其 0.96.1 候选版本及 Strict CDC 策略版本 2。修复补齐分析器提供给现有策略的协议事实。

## 独立参考和缺陷复现

`tests/reference/toggle/toggle.v` 同时是 OpenCDC 的被分析设计和独立仿真的被测模块。测试台的源周期为 10 ns，目的周期为 40 ns，不在相同时间采样。两个相隔 50 ns 的事件分别落入两个目的采样间隔，接收端观察到两个脉冲。另两个相隔 10 ns 的事件都落在 20 至 60 ns 的采样间隔内，翻转位在下一次采样前回到初值，接收端观察到零个脉冲。Icarus Verilog 13.0 实测如下。[Icarus Verilog](https://steveicarus.github.io/iverilog/)

```text
spaced: 2 source, 2 destination; burst: 2 source, 0 destination
```

仿真覆盖数字逻辑采样中的丢事件反例。亚稳态、器件实现和真实流量的最小事件间隔仍需独立验证。

```sh
iverilog -g2012 -s events_tb -o /tmp/opencdc-toggle.vvp \
  tests/reference/toggle/toggle.v tests/reference/toggle/events_tb.v
vvp /tmp/opencdc-toggle.vvp
opencdc analyze tests/reference/toggle/toggle.ocdc.json --quiet --require-clean --json /tmp/opencdc-toggle.json
```

基线识别出唯一跨域路径 `toggle_bridge.source_toggle → toggle_bridge.stage_1`，标为 `safe`，严格检查退出 0。修复后仍识别同一个路径、时钟对和同步器。路径显示 `needs-review` 和 `protocol-unverified`，报告包含最小事件间隔的假设，严格检查移交 JSON 后退出 5。普通分析退出 0。

## 实现和报告

- `src/cdc/AdvancedAnalysis.cpp` 保留翻转结构和既有必要条件，记录目的域采样与事件间隔的独立假设。已判失败的结构维持其判定。注册逻辑读取相邻采样仅提示可能有边沿检测。目的端使用组合 XOR 或只读取电平时，报告仍提示逐次事件的保真需要验证。
- `src/rules/RuleEngine.cpp` 和 `src/rules/Waiver.cpp` 将未验证的翻转路径留在审查中。路径已有更高严重级别时沿用该级别。豁免继续只作用于命中的规则。
- `src/engine/Report.cpp` 在 HTML 路径状态上保留审查。已豁免的规则命中仍带有豁免标记。JSON 格式和退出码接口保持兼容。
- CTest 检查注册和组合接收逻辑、多位独立翻转位、已知两级同步器的通过用例、规则豁免后的审查状态，以及精确端点和严格退出码。

## 固定真实工程结果

verilog-ethernet 源码固定在 `77320a9471d19c7dd383914bc049e02d9f4f1ffb`，采用上游 MIT 许可、原 RTL 和语料脚本原有约束。RGMII 通用配置使用 `eth_mac_1g_rgmii_fifo`，Arty 和 Nexys Video 使用各自 Vivado 板级输入，DE2-115 使用原 Quartus 输入。RGMII 的接收和发送结果使用相邻采样的组合 XOR。AD9361 fmcomms2 使用 ADI HDL 的 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f` 和 ZedBoard 配置。Taxi CNDM 使用 `cc70b270b910d369ab1ad7b3855e76399fd461f1` 的 ADM-PCIE-9V3 工程。项目入口、顶层、约束路径及获取方式见 [现有语料脚本](../../tools/ci/sv-corpus.sh)。

| 输入 | 路径数 | 从 safe 转入审查 | 原风险等级保持且补充协议事实 |
|---|---:|---:|---:|
| RGMII | 30 | 8 | 0 |
| Arty | 27 | 8 | 0 |
| DE2-115 | 16 | 4 | 0 |
| Nexys Video | 16 | 4 | 0 |
| fmcomms2 | 78 | 5 | 17 |
| Taxi CNDM ADM-PCIE-9V3 | 603 | 72 | 0 |
| NES | 680 | 0 | 4 |

逐对象对照核验了端点、时钟、指纹、规则命中、其它路径字段以及 CDC 统计。变化限于已识别翻转路径的状态、备注及未验证条件。NES 的四条受影响路径仍为原有违规。Intel Arria V RX 仍识别四条独立的 16 位恢复时钟交叉。

## 规模与验收记录

Apple Silicon macOS 上用同一 Release 编译器和固定合成输入比较。每个组合单次测量，期间另有测试运行。寄存器与路径统计一致，各次分析因刻意植入的违规返回 3。内存是十进制 MB。

| 规模 | 寄存器 / 路径 | 基线总耗时 / 峰值 RSS | 候选总耗时 / 峰值 RSS |
|---|---:|---:|---:|
| soc_100k | 102,378 / 17,788 | 0.66 s / 343.33 MB | 0.66 s / 331.76 MB |
| soc_1m | 1,023,456 / 177,745 | 21.58 s / 2,479.96 MB | 21.86 s / 2,480.34 MB |

macOS 无 Qt Debug 的 CTest 711/711，含 Qt Release 的 CTest 724/724。对同步器、规则、豁免及报告模块加 ASan/UBSan 插桩后，通过严格门禁的 CLI 验收脚本。最终 Release CLI 完整运行 SV/Verilog 和 VHDL/混合语言语料，分别通过 59 项和 49 项。DMG 校验通过，解包的 Qt 界面与 CLI 烟测确认了路径审查和退出 5。验收入口如下。

```sh
ctest --test-dir build/macos-cli --output-on-failure --no-tests=error --parallel 5
ctest --test-dir build/macos-gui --output-on-failure --no-tests=error --parallel 4
bash tools/ci/sv-corpus.sh build/macos-gui/bin build/corpus-sv
bash tools/ci/vhdl-corpus.sh build/macos-gui/bin build/corpus-vhdl
bash tools/ci/intel-rx-corpus.sh build/macos-gui/bin build/intel-rx-corpus
```

## 后续

对多比特重汇聚、缺级同步器、异步复位及接口级模型增加独立参考。现有分析不自动证明跨域事件速率，接收端若有特殊约束或反馈，应核对实际协议。企业试用仍需厂商参考结果、签名及分发授权等 [交付证据](../commercial-readiness.md)。
