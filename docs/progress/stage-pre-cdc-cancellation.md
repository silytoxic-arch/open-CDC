# 0.96.1 候选的前端、约束与建域取消

基线为 PR #11 的 `63bd6125e3cd80e077eb2b058963bfcb634049fc`，实现与回归提交为 `d6e82bbb5a4c7335a318aa92c3b56d013497cf61`。本轮沿用既有结果格式和 Strict CDC 策略版本 2。

## 取消的位置与结果

引擎在 HDL 前端、设计索引和约束读取、时钟建域分别发布进度，并在该阶段完成时提交数据与诊断。取消时保留先前阶段已完成的结果，当前阶段显示为已取消。Strict CDC 拒绝该次结果，同一项目可用新令牌重试。

Verilog、VHDL 和混合语言前端传递同一运行时取消令牌。检查点覆盖源文件、兼容重试、实例遍历、RTL 提取、VHDL 展开及混合语言链接。混合语言链接的临时包装目录在退出时清理，包含取消的退出路径。约束解释器在 Tcl 命令之间检查取消，时钟分析在扫描和追踪时钟源期间检查取消。

Slang 的语法树构建、设计展开和诊断计算以完整库调用执行，取消在当前调用返回后继续响应。单个 VHDL 文件的解析也在文件边界检查取消。

## 实测验证

Apple Silicon 上的 Release 构建在收到前端进度事件后延迟发出请求，使用单调时钟测量请求至会话返回。每组运行一次。四个基线运行都把前端标为完成，四个候选均把前端标为已取消，且均未进入 CDC 阶段。

| 固定工程 | 请求延迟 | 基线返回 | 候选返回 |
|---|---:|---:|---:|
| 1,023,456 个寄存器的 Verilog 合成工程 | 25 ms | 1,327 ms | 327 ms |
| taxi 的 ADM_PCIE_9V3 SystemVerilog 工程 | 25 ms | 3,411 ms | 171 ms |
| neorv32 VHDL 工程 | 25 ms | 270 ms | 155 ms |
| Microwatt Arty 混合语言工程 | 650 ms | 1,255 ms | 17 ms |

同一个百万寄存器工程在进入约束和时钟阶段约 25 ms 后分别发出请求。候选版在 264 ms 和不足 1 ms 内返回，当前阶段标为已取消，CDC 结果不可用。另一次混合语言测试观察到包装目录创建，并确认取消返回时已删除。

macOS Debug CLI 通过 716/716 项 CTest，Release Qt 通过 730/730 项。新增回归检查三个阶段的状态、已完成阶段的可用数据、取消后严格验收、取消期间的诊断以及新令牌重试。

真实工程回归通过 59 个 SystemVerilog 和 49 个 VHDL 配置。Arria V RX 专项报告保留四条独立的 16 位恢复时钟路径。基线和候选的 106 个固定工程配置中，104 个有 CDC 结果，两个保持不可用。比较了退出码、摘要、诊断、阶段状态与详情、时钟和完整 CDC 数据，各项一致。

macOS arm64 候选包通过磁盘映像校验、应用签名完整性校验，以及随包 CLI 和 Cocoa GUI 的取消、重试和正常分析烟测。DMG 的 SHA-256 为 `cc0510db846646a6c01432d9313598ba877d61ce61e4879d43b902467e6ce0a1`。

## 验证入口

```sh
ctest --test-dir build/macos-cli -R 'Cancellation stops the frontend|cancelled frontend cannot' --output-on-failure
ctest --test-dir build/macos-cli --output-on-failure --no-tests=error --parallel 5
ctest --test-dir build/macos-gui --output-on-failure --no-tests=error --parallel 4
bash tools/ci/sv-corpus.sh build/macos-gui/bin build/corpus-sv
bash tools/ci/vhdl-corpus.sh build/macos-gui/bin build/corpus-vhdl
bash tools/ci/intel-rx-corpus.sh build/macos-gui/bin build/intel-rx-corpus
```
