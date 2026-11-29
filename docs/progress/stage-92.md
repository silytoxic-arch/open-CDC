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

## PicoTiny：完整 CPU 与 HDMI 终端（本轮新增，验收进行中）

固定输入：`sipeed/TangNano-9K-example`，提交 `c3b795799f23de91982be52db4273a8eea100cdb`，`picotiny/project/picotiny.gprj`。只下载作分析，不复制上游源代码。

首次运行有 5 个未知 `SP` RAM 实例，CDC 未运行。根据 Gowin UG285 的单端口 RAM 接口新增仅在 Gowin 工程启用的 `SP` 模型：1/2/4/8/16/32 位存储、块选择、写模式、输出寄存器、可选流水输出、同步/异步输出复位。初始化内容不建模，沿用 `FE-PRIMITIVE-PARAM` 明确报告。`SPX9` 不在本次范围内。

修改后：45 个模块体、330 个寄存器（151208 位）、0 个锁存器、0 个未分析构造；3 个时钟，330/330 寄存器解析；0 错误、1 告警（CPU 未连接端口）。2 条 CDC 路径均为复位释放风险（外部 resetn 及 PLL LOCK 到复位计数器）。CPU 与 HDMI 数据时钟派生同步，不能把这两条复位路径当成异步数据验证。

新增最小测试以独立异步输入时钟驱动 RAM 数据，检查跨域路径保留、全部寄存器有域；反例：非 Gowin 工程的同名 `SP` 仍为错误。本地完整 CTest 699/699 通过。

完整真实工程语料正在运行。执行时修复了两个语料脚本的相对工作目录问题：先将工作目录转换为绝对路径再切换目录，避免生成文件落在不存在的重复子目录。脚本完整通过状态仍待确认；此处不宣称阶段 92 完成。

## 摄像头 FIFO 配置模型（验收进行中）

输入：`sipeed/TangMega-138KPro-example` 提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，`dvp_rgb/ov5640_480_272/ov5640_480_272.gprj`。
原始 FIFO HDL 加密，但相邻 `video_fifo.ipc` 完整给出配置。现在仅在 Gowin 模式、源文件包含保护指令、有相邻 FIFO 3.0 IPC 且配置受支持时，使用共用 FIFO CDC 抽象生成器替换该封装。支持独立时钟、等位宽、标准读、公共同步释放复位、无可选状态端口的配置。其他配置报告 `FE-GOWIN-IP`，保留原始 HDL，不按已支持处理。未加密 HDL 不替换；模型不用于功能仿真或实现等价证明。

依据：[Gowin FIFO 用户指南](https://www.gowinsemi.com/upload/database_doc/284/document/605450c9c2b95.pdf)，读写端口分属独立时钟域。使用共用 Gray 指针 FIFO 分析抽象，而非声称解密或验证了加密实现。

新增测试覆盖有效 IPC 的同步结构、未支持输出模式、明文 HDL 保留和非 Gowin 工程不替换。本地完整 CTest **700/700 通过**。

真实摄像头工程已从 2 个未知模块错误变为 0 错误、0 未分析构造，但只有 **16/92 寄存器的时钟解析**，不能算验证通过。根因：厂商共享原语名 `PLL` 被 Microchip PolarFire 模型接管，Gowin `CLKOUT0..6` 因此被忽略。下一步修复厂商模型选择并补齐 Gowin GW5 PLL 模型，再检查实际数据跨域。

两组全量语料进程仍在运行；当前已通过的逐项匹配不等同于全量完成。
