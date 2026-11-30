# 0.96.1 开发候选：Strict CDC 输入校验

基线为 `8224babe645a64a9dcd793c3006dcc983db863f5`（0.96.0）。豁免及约束修复提交为 `8f99dc1cef48e17c54bc2ea84efc8e39461502cd`。后续发现的协议门禁修复也记录在 [PR #6](https://github.com/silytoxic-arch/open-CDC/pull/6)。本轮优先修复可以把应复核的工程判为通过的输入处理缺陷。开发约定见根目录 [AGENTS.md](../../AGENTS.md)，后续任务见 [开发计划](../development-plan.md)。

## 缺陷与修复证据

用同一工程先跑 0.96.0，再跑 0.96.1。每次均使用 `analyze --require-clean --quiet --json <report>` 并解析完整报告。

| 输入 | 0.96.0 | 0.96.1 |
|---|---|---|
| `set_false_path -quiet` 带未知选项 | 退出 0，选项诊断是信息 | 退出 5，`ignored-constraint-options` |
| waiver 把 `source` 写成 JSON 数组，另有有效 `destination` | 退出 0，错误类型被读成缺省值，1 条命中被豁免 | 退出 1，`WAIVER-INVALID`，0 条命中被豁免，跨域违规保留 |
| waiver 的到期日是 `2099-02-31` | 退出 0，1 条命中被豁免 | 退出 1，`WAIVER-INVALID`，0 条命中被豁免，跨域违规保留 |
| 用同步后的使能采集多比特数据，数据稳定性未经验证 | 退出 0，路径已注明协议未经验证 | 退出 5，`unverified-protocol-paths`，路径和假设仍可审查 |

`engine/Acceptance` 按诊断代码识别被忽略的选项，Strict CDC 策略升级为版本 2。常规 CLI 分析仍保留原约束诊断级别。门禁直接读取路径上的 `synchronizerStatus` 和 `unverifiedConditions`，计数以路径为单位。在本轮复现的限定数据案例中，两个版本产生完全相同的跨域路径对象。已有豁免仅覆盖所匹配的规则命中，独立的协议条件仍需验证。 `engine/WaiverFile` 拒绝类型错误或日历无效的记录，并把错误的文件头或不可表示的 JSON 数字转成可归档诊断。 `rules/Waiver` 统一校验月长和闰年。已有有效 waiver、到期日当天的处理以及 JSON 报告格式版本沿用原有规则。

## 验收

在 Apple Silicon macOS 15.3.1、AppleClang 17 环境实测。构建使用 CMake 警告视为错误。Qt 6.8.3 Release 构建的最低目标系统为 macOS 14。

| 验收项 | 实测结果 |
|---|---|
| Debug CLI，无 Qt | CTest 710/710。 |
| Release CLI 和 Qt GUI | CTest 723/723，包括豁免新增与编辑、安装及界面烟测。 |
| ASan 与 UBSan | 对 CLI、豁免解析、日历和严格判定四个翻译单元加插桩，运行 `tests/cli/RunAcceptance.cmake` 通过。依赖库和其他分析模块沿用常规构建。 |
| Strict CDC 正反例 | 干净工程、已检查必要条件的两级同步器和有效豁免返回 0。HDL 解析失败、未解析模块和错误豁免返回 1。无时钟、假定时钟关系、显式黑盒、未约束源、静默忽略选项和未经验证的协议返回 5。过期豁免不再覆盖错误级跨域违规，返回 3。豁免审计的无效项返回 4。 |
| SystemVerilog 与 Verilog | 固定真实工程语料脚本退出 0，共 59 项通过记录，含预期的多驱动反例。 |
| VHDL 与混合语言 | 固定语料脚本退出 0，共输出 49 项通过记录，包含 IP 配置组。 |
| 真实工程严格门禁 | 对 PULP AXI 和 RGMII 工程启用严格门禁，分别保留 52、30 条 CDC 路径，并报告 20、7 条带未验证假设的路径。两项返回 5。 |
| NES 对照 | 本机同一锁定上游提交，用 0.96.0 和 0.96.1 分别输出报告。统计及 680 条路径语义一致，两个签名均为 `34bc3e904bc1eb2589044155453f09b5d600cc8e2c327814fe457b550b4bebe1`。 |
| Intel RX | 固定的 Arria V RX 封装复现四条独立恢复域到参考域的 16 位交叉。 |
| macOS 包 | DMG 和 TAR.GZ 构建通过。DMG 完整性校验通过。解包后的 Qt GUI 完成工程、路径及源码定位烟测，CLI 对 smoke 工程返回 5，JSON 包含策略 2 及预期阻断原因。解包 CLI 对未经验证的限定数据同样返回 5。 |

```sh
cmake --build build/macos-cli --parallel 5
ctest --test-dir build/macos-cli --output-on-failure --no-tests=error --parallel 5
cmake --build build/macos-gui --parallel 4
ctest --test-dir build/macos-gui --output-on-failure --no-tests=error --parallel 4
bash tools/ci/sv-corpus.sh build/macos-gui/bin build/corpus-sv
bash tools/ci/vhdl-corpus.sh build/macos-gui/bin build/corpus-vhdl
bash tools/ci/intel-rx-corpus.sh build/macos-gui/bin build/strict-audit/intel-rx
cpack --config build/macos-gui/CPackConfig.cmake -C Release -B build/strict-audit/packages
```

## 规模复测

用 Release CLI 在同一台机器运行 `analyze <project> --quiet --require-clean`。两个输入分别用 0.96.0 和 0.96.1 各跑一次。四次均为 0 分析错误，植入的 CDC 违规导致退出 3。另有语料回归或打包在运行。耗时和内存为单次观测值，RSS 使用十进制 MB。

| 设计 | 寄存器 / 路径 | 0.96.0 总耗时 / 峰值 RSS | 0.96.1 总耗时 / 峰值 RSS |
|---|---:|---:|---:|
| soc_100k | 102,378 / 17,788 | 0.61 s / 353.99 MB | 0.64 s / 342.75 MB |
| soc_1m | 1,023,456 / 177,745 | 19.90 s / 2,470.10 MB | 20.99 s / 2,482.86 MB |

复现输入见 [性能基准](../benchmarks.md)。本轮测量覆盖严格分析，报告导出和大型 GUI 另有独立验收项。

## 适用范围和后续

Strict CDC 通过表示本次结果没有触发已定义的阻断项。复杂同步协议、工具未覆盖的约束语义、器件实现和独立路径准确性仍需验证。下一阶段优先制作可审查的逐端点参考结果和故障注入样例，其次补齐大工程 GUI 取消与资源验证，再按真实配置选择新的厂商模型。商业验收还需要产品和 Qt 分发授权、签名、客户试用及定价证据。
