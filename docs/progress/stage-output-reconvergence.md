# 0.96.1 候选的顶层输出重汇聚

基线为 PR #9 的 `08ba15482a76302edf1ad24e7f189a7b31e8c61f`，实现与回归提交为 `3b2f7b0daea2559e7c30f1780aa3615f4e4ccc5c`。候选沿用 CDC-005 和 Strict CDC 策略版本 2。

## 独立反例

`tests/reference/output-reconvergence/rejoin.v` 对同一个源电平使用两条独立的两级同步链，然后在顶层将两个结果异或。Icarus Verilog 13.0 在一条链的第一级注入一个目的采样周期的延迟。71 ns 时，故障实例产生一个错误的比较结果，对照实例的比较结果为 0。91 ns 时，延迟链追上，两个实例均恢复为 0。注入模拟同步器采样周期偏差，器件亚稳态概率需要物理证据。

```sh
iverilog -g2012 -s rejoin_tb -o /tmp/opencdc-output-reconvergence.vvp \
  tests/reference/output-reconvergence/rejoin.v tests/reference/output-reconvergence/rejoin_tb.v
vvp /tmp/opencdc-output-reconvergence.vvp
ctest --test-dir build/macos-cli -R '^cli\.strict_cdc_check$' --output-on-failure
```

| 用例 | 基线严格退出 | 候选严格退出 | 候选报告 |
|---|---:|---:|---|
| 顶层输出计算两条链的异或 | 0 | 5 | 两条路径报告 CDC-005，位置为 `output_rejoin.mismatch` |
| 双向端口驱动侧计算异或 | 0 | 5 | 两条路径报告 CDC-005，位置为 `bidirectional_rejoin.mismatch` |
| 目的域寄存器采样异或 | 5 | 5 | CDC-005 保留原来的寄存器会合位置 |
| 两条链是互斥的多路选择分支 | 0 | 0 | 两条路径均安全 |
| 两条链分别驱动向量输出的两位 | 0 | 0 | 两条路径均安全 |

多位端口逐位检查。组合依赖分析沿用后续寄存器使用的互斥分支推导，只检查同一目的域中直接用于顶层组合输出的同步链末级。输出前有额外寄存器或输出组合来自不同目的域的同步链，需要对应的分析覆盖。

## 实测验证

macOS Debug CLI 通过 713/713 项 CTest，Release Qt 通过 726/726 项，包含 GUI、安装和严格验收。改动涉及的 CDC 和规则翻译单元启用 AddressSanitizer 与 UndefinedBehaviorSanitizer 后，严格验收脚本通过。SystemVerilog 的 59 项和 VHDL 的 49 项语料检查通过，Intel Arria V RX 仍识别四条独立恢复时钟交叉。

对照 106 个固定工程配置，其中 104 个产出 CDC 分析。对照验证的路径、统计、状态、指纹和普通退出码均一致。CDC-005 规则的适用性说明已随实现更新。

在 macOS 15.3.1（Apple Silicon，Apple Clang 17.0.0）对每个 Release 组合运行一次 `--require-clean`。四次均因基准中有意加入的违规返回 3。测量期间同时运行语料和 Qt 构建，数值仅记录该次运行。RSS 为十进制 MB。

| 输入 | 寄存器 / CDC 路径 | 基线耗时 / 峰值 RSS | 候选耗时 / 峰值 RSS |
|---|---:|---:|---:|
| soc_100k | 102,378 / 17,788 | 1.23 s / 368.38 MB | 1.15 s / 371.25 MB |
| soc_1m | 1,023,456 / 177,745 | 39.12 s / 2,613.00 MB | 33.27 s / 2,597.99 MB |

## 回归入口

```sh
ctest --test-dir build/macos-cli --output-on-failure --no-tests=error --parallel 5
ctest --test-dir build/macos-gui --output-on-failure --no-tests=error --parallel 4
bash tools/ci/sv-corpus.sh build/macos-gui/bin build/corpus-sv
bash tools/ci/vhdl-corpus.sh build/macos-gui/bin build/corpus-vhdl
bash tools/ci/intel-rx-corpus.sh build/macos-gui/bin build/intel-rx-corpus
```
