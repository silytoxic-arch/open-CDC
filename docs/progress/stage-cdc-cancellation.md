# 0.96.1 候选的 CDC 取消与重试

基线为 PR #10 的 `559da3b17180c31ceb4bce65d500bd3d607beeab`。实现与回归提交为 `2eabf4dbfeb785cb22b73767807c0fca2f58e3bf`。严格验收继续使用策略版本 2。

## 复现与修复

对固定合成工程运行 Release 版的 `AnalysisSession`。进度回调收到 `CDC path analysis` 后启动测试线程，由线程在给定延迟后设置会话共享的取消标志。使用单调时钟测量从设置标志到会话返回的时间，并检查阶段状态和路径数。基线仍完成整个 CDC 阶段并返回完整路径。百万寄存器用例在分析开始约 25 毫秒后发出请求，第一次复现等待了 17.1 秒。

分析器在构建依赖图、查找跨域路径、识别同步器和重汇聚，以及规则与豁免处理中检查取消标志。引擎保留已完成阶段的状态，并在整套 CDC 处理完成后发布结果。取消后的 JSON 显示 CDC 不可用，严格验收拒绝通过。

Qt 控制器从启动信号发出前开始记录运行状态。取消时，窗口回到空闲并保留同一项目上一次完成的结果，用户可以重新运行。前端解析及建域阶段仍在现有阶段边界响应取消。

## 实测验证

在 macOS（Apple Silicon，Apple Clang 17.0.0）配对运行两个 Release 构建，每组执行一次。延迟以 CDC 阶段开始为起点，表中时间从发出取消请求至会话返回，包含清理已分配的分析数据。测量期间有其他语料回归在运行。

| 固定工程 | 请求延迟 | 基线返回 | 候选返回 |
|---|---:|---:|---:|
| 102,378 个寄存器 | 25 ms | 599 ms | 8 ms |
| 1,023,456 个寄存器 | 25 ms | 26,770 ms | 16 ms |
| 1,023,456 个寄存器 | 1,500 ms | 24,919 ms | 357 ms |
| 1,023,456 个寄存器 | 8,000 ms | 17,515 ms | 700 ms |

四次基线均报告阶段完成并发布完整跨域路径，四次候选均显示已取消且无 CDC 结果。延迟取决于正在执行的检查及其资源清理开销。

本机 Debug CLI 通过 714/714 项 CTest，Release Qt 通过 728/728 项。新增引擎用例在 CDC 开始、规则检查和豁免处理三个边界分别取消，核对阶段、Strict CDC、JSON 和重试。新增 GUI 用例通过实际的 Cancel 动作验证按钮状态、保留上一次完整报告及重试。

另一次离屏测试将同一 Qt 窗口的实际 Cancel 动作接到 CDC 阶段开始后约 25 ms 的定时器。102,378 和 1,023,456 个寄存器的用例分别在动作触发后 8 ms 和 12 ms 回到空闲，随后重试分别得到 17,788 和 177,745 条 CDC 路径。

逐项对照 106 个固定工程配置的未取消运行。两个构建均在其中 104 项生成 CDC 分析，所有配置的普通退出码、阶段状态和描述、诊断、时钟及 CDC 报告一致。

对改动涉及的 CDC、规则及引擎翻译单元启用 AddressSanitizer 和 UndefinedBehaviorSanitizer 后，10 万寄存器取消用例通过。SystemVerilog 语料通过 59 项，VHDL 语料通过 49 项，固定的 Arria V RX 用例继续识别四条独立的恢复时钟交叉。

## 回归入口

```sh
ctest --test-dir build/macos-cli -R 'Cancellation with clocks' --output-on-failure
ctest --test-dir build/macos-gui -R '^gui\.cancellation$' --output-on-failure
ctest --test-dir build/macos-cli --output-on-failure --no-tests=error --parallel 5
ctest --test-dir build/macos-gui --output-on-failure --no-tests=error --parallel 4
bash tools/ci/sv-corpus.sh build/macos-gui/bin build/corpus-sv
bash tools/ci/vhdl-corpus.sh build/macos-gui/bin build/corpus-vhdl
bash tools/ci/intel-rx-corpus.sh build/macos-gui/bin build/intel-rx-corpus
```
