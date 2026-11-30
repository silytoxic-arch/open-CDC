# 开发候选验收记录

## 0.96.1 Strict CDC 输入校验

候选基线为 `8224bab`。本机 CLI、Qt、SV、VHDL/混合语言、Intel RX、NES 对照和规模复测已完成。macOS ARM64 DMG 和 TAR.GZ 已生成并通过完整性与解包运行验证。回归命令及范围见 [阶段 96.1](progress/stage-96.1.md)。

跨平台 CI 和审查记录见 [PR #6](https://github.com/silytoxic-arch/open-CDC/pull/6)。正式发布另需干净环境的安装与升级、签名及授权证据，见 [商业交付与定价验证](commercial-readiness.md)。

## 0.96.1 候选增量：翻转同步器事件保真

使用独立 RTL 仿真复现目的端丢事件，对照基线严格门禁和固定真实工程的逐路径结果。相关回归、规模数据和适用范围见 [事件保真阶段记录](progress/stage-toggle-event-verification.md)。

## 0.96.1 候选增量：同步器输出旁路

补齐顶层输出在达到最小同步级数前读取链路时的结构检查。独立 RTL 仿真、严格门禁正反例和回归入口见 [输出旁路阶段记录](progress/stage-synchronizer-output-taps.md)。

## 0.96.1 候选增量：异步复位释放

复核复位链各级的有效复位条件与置位值，分别报告已确认的违规和待审查路径。独立仿真、严格验收和回归入口见 [复位释放阶段记录](progress/stage-reset-release-verification.md)。

## 0.96.1 候选增量的顶层输出重汇聚

记录独立同步链在顶层输出的重汇聚，包括双向端口的驱动侧。故障注入、互斥分支和现有工程对照见 [输出重汇聚阶段记录](progress/stage-output-reconvergence.md)。

## 0.96.1 候选的 CDC 取消与重试

验证取消延迟、取消结果的严格验收、图形界面重新运行及常规报告对照。详见 [取消与重试阶段记录](progress/stage-cdc-cancellation.md)。

## 0.96.1 候选的前端、约束与建域取消

验收检查阶段状态、取消后重试、混合语言临时文件清理及未取消运行的语料对照。详见 [前端与建域取消记录](progress/stage-pre-cdc-cancellation.md)。

## 0.96.1 候选的 Gowin FIFO 占用量接口

在原始 Tang Mega 138K Pro 音频工程中验证 Gowin FIFO 3.0 的写计数与近空标志，并用公开生成的网表核对端口时钟。原始 OV5640 工程的两个指针宽度已校正。详见 [Gowin FIFO 阶段记录](progress/stage-gowin-fifo-status.md)。

## 0.96.1 候选的流水输出重汇聚

独立故障注入覆盖同步链之后的目的域流水寄存器。CDC-005 依照配置的深度检查这类顶层输出，严格验收会阻断未豁免的重汇聚风险。详见 [流水输出重汇聚记录](progress/stage-pipelined-output-reconvergence.md)。

## 0.96.1 候选的顶层多位输出判定

故障注入验证逐位同步的多位值可能在顶层组合读取时失去一致性。CDC-008 报告已识别的联合读取，并记录输出位置和深度。详见 [多位输出验证](progress/stage-multibit-output-incoherency.md)。

## 0.96.1 候选的 Gowin FIFO 读输出寄存器

原始 Cam2DVI FIFO 验证读时钟域、输出和占用端口的位宽，以及外部异步采样的严格验收判定。两种读使能模式经过文档参考仿真。详见 [Gowin FIFO 读输出验证](progress/stage-gowin-registered-fifo.md)。

原始 Cam2DVI DVI TX 验证外部像素和串行时钟的依赖。相同的 5:1 频率比分别按异步和派生时钟测试 Strict CDC。详见 [DVI TX 时钟验证](progress/stage-cam2dvi-dvi-clock-metadata.md)。

原始 Cam2DVI 帧缓冲网表验证三组时钟、双向 FIFO 的存储依赖及 Strict CDC 对全局复位和未验证协议的阻断。详见 [帧缓冲网表验证](progress/stage-gowin-frame-buffer-netlist.md)。

Cam2DVI DDR3 分频器验证原板 SDC 可绑定公开网表中的转义实例。单测覆盖直接命中优先和歧义拒绝。详见 [时钟引脚验证](progress/stage-gowin-flat-netlist-clock-pins.md)。

Cam2DVI 两份原始公开网表与原板 SDC 的整板用例验证四路读 DQS、写时钟来源和严格验收阻断。详见 [整板验证](progress/stage-gowin-cam2dvi-ddr3-netlists.md)。

## 0.94.0 开发交付验收记录

范围：接手开发计划 P0–P3，以及语料回归暴露的多驱动漏报修复。下表区分本机实测和远端检查；合并以 [PR #1 全部检查通过](https://github.com/silytoxic-arch/open-CDC/pull/1/checks) 为门禁，不能用单一平台结果替代。包作为验证/交付产物，不代表已发布 GitHub Release。

| 要求 | 验证记录与入口 |
|---|---|
| P0：PR 自动检查，核心/CLI 无 Qt | macOS 编译与 filelist 自移动修复；Windows Debug/Release、Linux/macOS Release、架构依赖检查均已接入 PR |
| P1：新的真实 Gowin 视频输入，保留原始约束 | OV5640 原始 `.gprj`：84/84 寄存器、0 错误/告警，7 条路径；RGB LCD/PicoTiny/OV5640 固定输入摘要进入语料脚本 |
| P2：RX 恢复时钟独立，实际 core clock 建域 | AV/CV 正反例与原始 nEXO RX 封装集成：4 个独立恢复域跨域路径；Linux/macOS CI 集成通过；完整 nEXO 顶层不计为已通过 |
| 完整核心与真实语料 | 本机核心 706/706；SV 58 项、VHDL/混合语言 49 项脚本均退出 0；含原有预期诊断，不宣称每个上游输入都无错误 |
| NES 跨平台一致性 | 旧版 Linux 556/macOS 572，根因是显式多驱动总线任取一个驱动；修复后两边各 680，逐路径语义与统计一致，候选 CI [46268039598](https://github.com/silytoxic-arch/open-CDC/actions/runs/46268039598) 对照门禁通过 |
| macOS GUI/部署/归档 | 0.94.0，Release、Qt 6.8.3、最低系统 14.0、warnings as errors，719/719；DMG/TGZ 生成、TGZ 解包 GUI/源码跳转、JSON/HTML/CSV 导出、DMG 完整性检查通过 |
| Windows GUI/安装包 | 最终 Windows Debug/Release 测试、安装部署烟测与 Release ZIP/NSIS 构建由 [PR CI](https://github.com/silytoxic-arch/open-CDC/pull/1/checks) 验证，包保留为对应运行的 `OpenCDC-windows-x64` artifact |
| 规模基准 | 最终核心 100k：0.60 s/334.74 MB；1m：19.53 s/2490.81 MB，统计不变；环境、单位和单次测量限制见 [benchmarks](benchmarks.md) |
| 文档与版本 | CMake 与 README 为 0.94.0；阶段 92–94、原语模型、开发计划与性能文档记录能力和限制；打包时核对 CLI 版本 |
| 合并与交付 | 所有 PR 检查通过后合并；本机 macOS 包和 Windows CI 包可供下载，不额外创建 GitHub Release |

MSVC 首次候选在新增测试常量的 signed/unsigned 比较上触发 `/WX`，已改为无符号常量；分析器实现未变。首轮失败保留在 Actions 历史，不将它算作测试通过。

主要复现入口：

- `ctest --test-dir <build> --parallel 8 --output-on-failure --no-tests=error`
- `bash tools/ci/sv-corpus.sh <bin-dir> <work-dir>`
- `bash tools/ci/vhdl-corpus.sh <bin-dir> <work-dir>`
- `bash tools/ci/intel-rx-corpus.sh <bin-dir> <work-dir> [固定提交检出]`
- `bash tools/ci/nes-repro.sh <bin-dir> <output-dir> [固定提交检出]`
- `python3 tools/ci/compare-nes.py <Linux nes.json> <macOS nes.json>`
- `cpack --config <build>/CPackConfig.cmake -C Release -B <output-dir>`

模型边界和逐路径变化依据见 [阶段 94](progress/stage-94.md)。后续 Arria 10、复杂 FIFO 模式和新板级输入需要独立回归，不属于本轮已完成能力。
