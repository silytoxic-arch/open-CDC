# macOS 命令行协议审查状态

## 已验证的问题

GUI 和 HTML 路径表已经采用 reviewStatus，但 CLI 仍打印原始规则状态。smoke 工程的路径 #0 是 qualified-data/protocol-unverified，没有规则命中；旧终端将其显示为 safe，总计和时钟对均仅计 4 条需要审查的路径。实际可读审查结果应为 5 条。

严格模式没有误放行：该工程原来就退出 5。本阶段修正终端信息，未更改 CDC 算法、规则、豁免或严格验收，策略仍为 282。

## 修改

终端路径标签使用 reviewStatus，汇总及按时钟对计数使用同一投影。原始状态与审查状态不同时，在路径行保留 `rule-status=safe`，并继续打印 synchronizerStatus 和 unverified 条件。正常两拍同步器仍显示 safe。

JSON、CSV 中的原始规则状态不变。README 和豁免教程中的可执行终端示例同步更新，并说明审查计数和原始机器字段的区别。

## 验证

新增 `cli.protocol_review` 覆盖三组工程、完整/安静输出、普通/严格模式，共 12 次 CLI 调用：

- smoke：普通退出 0、严格退出 5；终端审查数 5，JSON 原始审查数 4；路径 #0 显示 needs-review 和 rule-status=safe，正常路径 #2 仍为 safe。
- 独立协议工程：两个 crossing、没有错误或警告规则违规，翻转事件和限定数据的协议仍未验证；普通退出 0、严格退出 5。终端审查数 2，JSON 原始审查数 1，限定数据原始状态为 safe。
- 受输入时钟约束的正常两拍同步：审查数 0，普通及严格均退出 0；路径保持 safe。

对相同 smoke 输入，修复前后 JSON 的 summary、acceptance、elaboration、cdc、clockAnalysis、rtl、diagnostics、project、cdcAnalysisAvailable 完全一致，四类 CSV 字节一致。初始 smoke 回归在旧实现上因计数遗漏而失败，修改后通过。相关 mixed、clock-pair、README 与豁免教程回归通过。

完整 CTest：1,145 项全部通过。165 项桌面测试串行执行，监测最多一个应用进程，结束后无残留。

构建与检查命令：`cmake --build "$BUILD" -j 6`；`ctest --test-dir "$BUILD" -R '^cli.(protocol_review|analyze_mixed|clock_pairs|waiver_tutorial|readme)$' --output-on-failure`。BUILD 为本机临时目录内的 macOS arm64 Release 构建，不执行其他平台。

Desktop 嵌套 project.f 的系统读取等待仍未解决，本阶段没有修改系统权限。
