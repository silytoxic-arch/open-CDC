# 阶段 92：Gowin 视频工程验证（进行中）

日期：2026-11-29。阶段尚未完成，不更新版本。

## 固定输入

上游：sipeed/TangNano-20K-example，提交 `e23949a0a77381b94960cbc4e97a7c5e5ba8d222`。
直接读取原始 `.gprj` 和 `impl/project_process_config.json`，没有改写上游 RTL。
仓库根目录未发现通用 LICENSE；仅拉取分析，不复制或分发设计源代码。

## 已验证

`rgb_lcd/lcd_800_400/cross_bar/800_480_cross_bar.gprj`：

- 4 个模块体、12 个寄存器、0 个锁存器、0 个未分析构造。
- 2 个时钟，12/12 寄存器有时钟域；PLL 输出 33 MHz，与输入派生同步。
- 0 错误、0 告警、0 跨域路径。工程没有时序约束文件，输出时钟周期来自 PLL 参数。
- 修复导入器不识别 `Vlg_Std_2001` 的问题；保留旧拼写，未知拼写仍报告诊断。
- 将该设计加入 SV 语料脚本，固定上游提交并检查寄存器、时钟、诊断和路径摘要；单独执行新增的同一条匹配检查通过。

`hdmi/hdmi.gprj` 首次分析：2 错误、5 告警，CDC 没有运行。
其中 `~rgb2dvi.DVI_TX_Top` 在加密 HDL 内，另有未知 `GSR`。
不能把跳过加密代码或黑盒分析当作完整验证；本阶段尚未给出加密 DVI IP 的模型。

## 验证与后续

本地 AppleClang 17 Debug，无 GUI，warnings as errors，完整 CTest 698/698 通过。
`bash -n tools/ci/sv-corpus.sh` 与 `git diff --check` 通过。
完整 SV/VHDL 语料本次尚未重跑。

RGB LCD 只证明导入及派生时钟行为，没有 CDC 路径；阶段 92 仍需一个可分析的、具有实际跨域数据路径的视频设计，再按开发计划执行完整语料回归。RX 模型、GUI 及发布验收也尚未完成。

另：首批 PR 的 macOS CI 因 macos-14 runner 已退役而取消；更新为 macos-15。Windows Debug 首轮 CI 已成功，其他平台以最新提交的检查结果为准。
