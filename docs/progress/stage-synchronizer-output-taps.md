# 0.96.1 候选增量：检查提前暴露的同步级

本轮基线为 `5a016fffdd5e9e6c76a30021f20f7781478b9d87`（PR #7）。实现和回归提交为 `f069fa8623d3b71fccaf8dfd0ca528909f290cff`。保留 0.96.1 候选版本和 Strict CDC 策略版本 2。该策略已经阻断路径违规和未验证条件，本轮补足同步链分析提供的结构证据。

## 独立反例

`tests/reference/output-tap/tap.v` 的发送寄存器和目的三级链位于子模块。缺陷用例 `early_tap` 把第一级和第二级同时连接到顶层输出。对照用例 `clean_chain` 只连接第二级。两者使用相同的源时钟、目的时钟和约束。

Icarus Verilog 13.0 仿真显示，输入变化后，目的域第一级在 30 ns 采到新值，第二级在 50 ns 采到新值。第一拍旁路的端口比正常输出早一个采样周期。该仿真证明端口实际观察的级数，物理亚稳态和 MTBF 需要独立的器件证据。

```sh
iverilog -g2012 -s stages_tb -o /tmp/opencdc-output-tap.vvp \
  tests/reference/output-tap/tap.v tests/reference/output-tap/stages_tb.v
vvp /tmp/opencdc-output-tap.vvp
opencdc analyze tests/reference/output-tap/early_tap.ocdc.json \
  --quiet --require-clean --json /tmp/opencdc-output-tap.json
```

| 用例 | 基线严格退出 | 候选严格退出 | 结论 |
|---|---:|---:|---|
| 第一级直接暴露到顶层 | 0 | 5 | `early_tap.c.tx → early_tap.c.meta` 仍为同一条路径，产生 CDC-002，报告指向 `early_tap.early` |
| 第二级输出，最低两级 | 0 | 0 | 子模块中未接到顶层的第一级端口不影响同步链判断 |
| 第二级输出，最低三级 | 0 | 5 | 三个寄存器都存在，输出实际只等待两级 |
| 第三级输出，最低三级 | 0 | 0 | 输出达到设置的级数 |

普通分析仍将 CDC-002 作为警告级违规，以上缺陷用例在普通模式返回 0。严格模式保留 JSON 后返回 5。

## 实现

- `src/cdc/CdcAnalyzer.cpp` 使用共享依赖图追踪顶层输出及受驱动的双向端口，对寄存器位建立读者索引。只核对早于 `minSyncStages` 的级。区间命中后对多位来源重新核对实际逻辑依赖。`q[0] ^ q[2]` 的反例保留第 1 位的安全判定，读取该位的组合输出仍能触发 CDC-002。
- `src/cdc/AnalyzerState.h` 和 `src/cdc/CdcModel.h` 保留一个代表性旁路端口和失败条件。顶层输出直连、跨层次别名及通过组合逻辑驱动都可进入检查。
- `src/rules/RuleEngine.cpp` 让 CDC-002 报告已确认的单比特提前输出。多比特路径保留结构失败条件并继续按已有多比特规则和严格策略判定。
- `tests/cdc/test_cdc.cpp` 验证组合输出只触及实际依赖的寄存器位。原多比特 CDC-008 相关用例只公开最终级，继续单独验证逐位捕获的数据一致性问题。

组合依赖以现有源位区间筛选候选，通过锥内逻辑重新核对命中的具体位。动态选择仍按所有可能依赖进行静态分析。检查涵盖此分析顶层的可见端口，外部板级连接需提供相应工程或独立证据。

## 实测验证

macOS Debug 无 Qt 通过 713/713 项 CTest，Release Qt 通过 726/726 项，包含严格门禁、GUI 与安装烟测。对 `CdcAnalyzer.cpp` 和 `RuleEngine.cpp` 启用 AddressSanitizer 和 UndefinedBehaviorSanitizer 后，CLI 验收脚本及非连续位反例均通过。VHDL 语料通过 49 项检查。Intel Arria V RX 保留四条独立的 16 位恢复时钟交叉。

对语料脚本中的 106 个固定项目配置分别运行基线及候选并逐路径比较，其中两个配置在两边均未产出 CDC 分析。两边的退出码和 CDC 统计相同。唯一的路径级差异是 208 条路径删除了附加寄存器读者计数为 0 的旧备注。原备注在任意位存在额外读者时显示第一条所示位的计数，因而可能显示为 0。这些路径的结构条件、状态和规则命中相同。

在 macOS 15.3.1（Apple Silicon，Apple Clang 17.0.0）上使用相同 Release 配置运行固定合成输入。四次均使用 `--require-clean`，因刻意植入的违规返回 3，寄存器和路径统计一致。表中各组合只运行一次，同期有语料和差异检查，耗时和峰值 RSS 供复现参考。RSS 为十进制 MB。

| 输入 | 寄存器 / CDC 路径 | 基线耗时 / RSS | 候选耗时 / RSS |
|---|---:|---:|---:|
| soc_100k | 102,378 / 17,788 | 1.04 s / 351.06 MB | 1.05 s / 396.43 MB |
| soc_1m | 1,023,456 / 177,745 | 31.59 s / 2,558.13 MB | 30.40 s / 2,615.13 MB |

## 验收入口

```sh
ctest --test-dir build/macos-cli --output-on-failure --no-tests=error --parallel 5
ctest --test-dir build/macos-gui --output-on-failure --no-tests=error --parallel 4
bash tools/ci/sv-corpus.sh build/macos-gui/bin build/corpus-sv
bash tools/ci/vhdl-corpus.sh build/macos-gui/bin build/corpus-vhdl
bash tools/ci/intel-rx-corpus.sh build/macos-gui/bin build/intel-rx-corpus
```

下一阶段继续独立验证多比特重汇聚和异步复位，并将实际结果纳入商业交付的准确性证据。
