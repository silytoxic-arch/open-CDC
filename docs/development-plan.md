# OpenCDC 后续开发计划

更新日期：2026-11-29。接手基线：`a493905`，版本 **0.91.0**。

## 接手时的判断

工具已具备完整的分析链路：工程导入 → Verilog/SystemVerilog（slang）与自研 VHDL 前端 → 共用 IR → 时钟关系 → CDC 路径及同步结构识别 → CDC-001～010 → waiver 与 JSON/HTML/CSV/GUI 报告。后续以真实工程暴露的缺口为依据增量修改，沿用现有架构。

证据与边界：

- [阶段 91](progress/stage-91.md)记录了 707 个测试、55 项 SV 和 49 项 VHDL 语料；这些是该阶段的历史结果，不代表此次接手已重新运行全部语料。
- 接手时 main 的[最近一次 Windows CI](https://github.com/silytoxic-arch/open-CDC/actions/runs/42930958823)成功；仓库没有开放的 Issue/PR。
- README 的状态停留在阶段 60，与 CMake 版本及进度报告不一致；原 CI 仅在 main 推送或手动触发时测试 Windows。
- Intel Native PHY 模型目前只覆盖 TX 并行侧；RX 恢复时钟、RX 数据路径及 Arria 10 等型号尚未建模。不能把 TX 模型直接当作 RX 支持。
- 百万寄存器性能数据来自 0.7.0，升级前端、IR 和识别逻辑之后需要重新测量，不能当作当前版本性能保证。

## 优先级与验收

| 顺序 | 工作 | 交付与验收 |
|---|---|---|
| P0 开发基线（本次启动） | 修正文档状态；PR 自动检查；Linux/macOS 核心回归；补齐 macOS 构建和测试 preset | Windows Debug/Release 及 Unix Release 的构建和测试在 PR 上可见；本项目告警作为错误；记录本机实测结果及未覆盖项 |
| P1 阶段 92：真实视频工程 | 沿用阶段 91 下一步，先选一个尚未进入语料库的 Gowin 或 Lattice 视频工程 | 固定上游完整提交 SHA、许可证、顶层、源文件和原始约束；保存首次诊断；新增可复现的语料检查；逐项解释错误、未分析构造及未解析时钟，不以黑盒或减少检查掩盖缺口 |
| P2 RX 收发器 | 从一个有可取得 RTL/IP 配置的 Intel RX 工程提取最小用例，再实现所需模型 | 恢复时钟是独立时钟源；RX 并行寄存器按实际 core clock 建域；参考时钟不能被误作恢复时钟；测试未约束、独立约束、多个通道和不同 TX/RX 配置；未支持接口明确报告 |
| P3 发布验证 | 重跑真实语料和规模基准，核对报告及打包 | 全部既有单元/CLI 测试通过；SV/VHDL 语料逐项核对差异；重测 100k/1m 寄存器耗时与峰值内存并记录机器、编译器、版本；Windows 包和 macOS GUI 分别冒烟验证 |

阶段 92 候选优先从现有 `sipeed/TangNano-20K-example` 的非 NESTang 视频示例筛选；若没有足够的多时钟域行为，再选择新的 Lattice 视频工程。现有 NESTang 和 f32c SDRAM 视频工程已经在语料库中，不能算新增验证。候选在取得源代码和约束前，不承诺型号支持或完成时间。

## 每个分析器变更的完成条件

1. 将真实工程的失败缩减成最小测试，包含应支持的正例和不能误识别的反例。
2. 只修改实际需要的层：工程导入、前端、IR、时钟、CDC 或规则；保持核心和 CLI 不依赖 Qt。
3. 跑受影响的测试与完整 CTest；前端、IR、厂商模型、时钟或规则改动还要跑两组真实语料。路径数或同步状态变化必须人工解释，不能直接更新期望值。
4. 在阶段报告中记录首次结果、修改、最终诊断、命令、工具链及已知限制；更新版本和 README 中受影响的能力说明。
5. 使用开发分支和 PR 提交可审查的改动；CI 通过后再合并。未实际执行的 GUI、平台或语料验证明确保留为待办。

## 回归命令

```sh
# Linux：核心及 CLI，无需 Qt
cmake --preset linux-gcc-ci -DOPENCDC_BUILD_GUI=OFF
cmake --build --preset linux-gcc-ci-release --parallel 3
ctest --preset linux-gcc-ci-release --parallel 3 --no-tests=error

# macOS：核心及 CLI，无需 Qt（需要 Ninja）
cmake --preset macos-ci -DOPENCDC_BUILD_GUI=OFF
cmake --build --preset macos-ci-release --parallel 3
ctest --preset macos-ci-release --parallel 3 --no-tests=error

# 真实工程回归：需联网拉取各自锁定的上游提交，使用 bash
bash tools/ci/sv-corpus.sh build/linux-gcc-ci/bin/Release build/corpus-sv
bash tools/ci/vhdl-corpus.sh build/linux-gcc-ci/bin/Release build/corpus-vhdl
```

多配置构建的可执行文件目录按实际配置使用 `bin/Release` 或 `bin/Debug`。Windows 继续使用 `windows-msvc-ci-debug` / `windows-msvc-ci-release`。接手基线提交没有变更分析器版本；后续候选已更新为 0.94.0，阶段 92–94 与最终验收见下文。

## 本次接手的验证记录

2026-11-29，macOS / AppleClang 17.0.0，Debug，GUI 关闭，`OPENCDC_WARNINGS_AS_ERRORS=ON`：

- 首次构建在 `Nextpnr.cpp` 失败：Apple libc++ 没有浮点 `std::from_chars`。改用 classic locale 的完整数字读取；拒绝非有限值，输出 SDC 同样固定小数点格式。新增科学计数法、非法数字和进程 locale 改变的测试。
- 修复编译后首轮 CTest：695/696 通过；`.f` 展开测试失败。原因是去重时对路径和 library 字符串自移动，Apple libc++ 将路径清空。改为仅在下标不同时移动，并增加含重复项、原位项及移位项的 library 对齐测试。
- 最终构建通过，完整无 GUI CTest **697/697 通过**（6.43 秒，8 并发）；包含 CLI、报告、打包布局和小规模 benchmark 回归。CMake preset 可列出，`git diff --check` 通过。

复现命令（此机器没有 Ninja/Qt，使用默认 Makefiles）：

```sh
cmake -S . -B build/macos-cli -DOPENCDC_BUILD_GUI=OFF -DCMAKE_BUILD_TYPE=Debug -DOPENCDC_WARNINGS_AS_ERRORS=ON
cmake --build build/macos-cli --parallel 8
ctest --test-dir build/macos-cli --parallel 8 --output-on-failure --no-tests=error
```

本次尚未重跑两组联网真实语料、完整 GUI、Linux/Windows 新改动或大规模性能基准；新增 GitHub CI 的结果以 PR 检查为准。阶段 92 的新视频工程验证仍待实施。


## 本轮实现与验收进展

交付版本 **0.94.0**（阶段 92–94），开发 PR #1；合并前以 PR 全部检查通过为门禁。

- P0 已修复 macOS 编译与 filelist 自移动；PR 自动执行 Windows Debug/Release、Linux/macOS Release，以及原始 NES 的双平台逐路径比较。
- P1 已用原始 OV5640 `.gprj` 补齐新的真实 Gowin 摄像头语料；RGB LCD、PicoTiny 一并回归，保留上游约束。增加受限 SP RAM、FIFO IPC 和静态 GW5 PLL 建模。
- P2 已实现 AV/CV Standard PCS RX 的独立恢复时钟和实际 core clock 建域；原始 nEXO 封装的集成脚本可复现。串行/CDR 及完整 nEXO 顶层不在已验证能力内。
- P3 发现并缩减接手前的 NES 跨平台漏报，新增显式多驱动依赖规范化。本机 706 项核心、719 项 GUI/部署、58 项 SV、49 项 VHDL 全部通过，最终规模复核及 macOS 包已完成。Linux/macOS 各 706 项与 NES 逐路径一致性门禁通过；Windows 两种配置及安装包的最终记录见 PR 检查。

最终证据和剩余门禁见 [验收清单](release-checklist.md)，修复原理见 [阶段 94](progress/stage-94.md)。后续优先根据真实工程的诊断选择下一个厂商/IP 接口；Arria 10 RX、更复杂 Gowin FIFO 模式和完整 nEXO 板级输入仍需独立需求、可取得的配置与回归，不属于本轮完成声明。


## 阶段 95

选择了上一轮因受保护 DVI TX IP 而无法完成分析的 Tang Nano 20K HDMI 工程。0.95.0 按公开接口和原始 IPC 建模，保留原始 SDC 的时钟关系与上游诊断。新增固定提交的 HDMI 语料检查和独立时钟反例。对应证据见 [阶段 95](progress/stage-95.md)。后续仍按可取得的工程和配置分别评估 Arria 10 RX、Gowin FIFO 的其他模式以及 nEXO 整板缺失 IP。


## 商业交付

进入 0.96.0 后按 [商业交付与定价验证](commercial-readiness.md) 推进。先解决会造成客户 CI 误放行的分析验收问题，补齐分发材料与独立参考验证，再用有授权的客户项目验证交付和报价。兼容性功能继续按真实项目的缺口排序。


## 2026-11-30 接管复核与开发顺序

复核基线为 `8224babe645a64a9dcd793c3006dcc983db863f5`，主分支版本 0.96.0。沿用既有 C++20、Qt6、双 HDL 前端、统一 IR 和 10 条 CDC 规则。检查了构建预设、测试和交付脚本、导入与分析流水线、豁免及约束诊断、历史阶段报告和商业验收差距。根目录新增 [AGENTS.md](../AGENTS.md) 记录后续开发约定。以候选提交的实际结果和 [阶段记录](progress/stage-96.1.md) 为准。

| 顺序 | 开发项 | 验收证据 |
|---|---|---|
| P0 | 修复 Strict CDC 对错误豁免、静默忽略约束选项和未验证协议的放行 | 正反例核对退出码、原因、报告可归档及豁免命中数。运行 CLI、Qt、真实工程回归并完成 PR 审查 |
| P1 | 建立独立路径参考与故障注入 | 先覆盖异步单比特、缺级同步器、多比特汇聚和复位。按时钟对和端点记录预期，保留外部报告或独立审查证据 |
| P2 | 以现有语料的真实缺口评估厂商支持 | 按可取得的 Arria 10 RX、Gowin FIFO 模式或 nEXO 配置排序。保留原始输入并验证接口与约束 |
| P3–P4 | 大工程报告与跨平台质量 | [PR #5](https://github.com/silytoxic-arch/open-CDC/pull/5) 提供候选寄存器清单导出。独立评估大型工程的 GUI 响应、取消与稳定性 |
| P5 | 安装、独立验收与商业准备 | 核对分发包、签名、产品与 Qt 授权。用授权试用记录成本及购买反馈，详见 [商业交付](commercial-readiness.md) |


## 翻转同步器事件保真

独立 RTL 仿真已覆盖事件间隔充足和两个事件落入同一目的采样间隔的正反例。OpenCDC 保留已识别的同步器结构，对事件间隔未验证的路径保留审查状态，并沿用严格策略的协议阻断项。下一批参考用例按独立单比特时钟对、缺级同步器、多比特汇聚及异步复位扩展。详见 [阶段记录](progress/stage-toggle-event-verification.md)。

## 提前暴露的同步器输出

独立 RTL 仿真确认第一拍旁路比正常第二拍早一个目的时钟采样。顶层输出的位级依赖现纳入同步链结构检查，Strict CDC 会阻断过早暴露的路径。后续优先扩展多比特重汇聚与异步复位的独立用例。详见 [输出旁路阶段记录](progress/stage-synchronizer-output-taps.md)。

## 异步复位释放

独立仿真确认复位极性与置位值分别可以破坏两拍复位链。CDC-006 检查各级的有效复位条件与释放值，给无法验证的路径保留审查状态。下一批独立用例优先验证多比特重汇聚。详见 [复位释放阶段记录](progress/stage-reset-release-verification.md)。

## 顶层输出重汇聚

故障注入仿真确认，两条独立同步链的采样周期相差一拍时，直接组合两者的顶层输出可产生错误结果。CDC-005 已覆盖同一目的域的末级同步器在顶层输出位上的组合依赖。后续独立用例继续验证多比特数据一致性以及输出前有额外寄存器的情况。详见 [输出重汇聚阶段记录](progress/stage-output-reconvergence.md)。

## 大工程的 CDC 取消与重试

对固定百万寄存器工程复现了取消请求被忽略、阶段仍显示完成的问题。现在 CDC 分析及规则与豁免阶段会检查取消，界面能从取消恢复到空闲并重新分析同一项目。详见 [取消与重试阶段记录](progress/stage-cdc-cancellation.md)。

前端、设计索引、约束解释及建域也各自响应取消。各阶段在完成后发布结果，第三方解析库调用保留调用边界。详见 [前端与建域取消记录](progress/stage-pre-cdc-cancellation.md)。

## Gowin FIFO 占用量接口

Tang Mega 138K Pro 的原始 SD 卡音频工程复现了 Gowin FIFO 写计数配置无法分析的问题。候选支持匹配公开封装的读写计数和单一常量近空阈值，并修正 FIFO 3.0 的深度编码。原始工程、端口时钟及回归范围见 [Gowin FIFO 阶段记录](progress/stage-gowin-fifo-status.md)。

## 含流水寄存器的顶层输出重汇聚

独立仿真确认，目的域增加一级流水寄存器会将错误输出推迟一拍。CDC-005 在配置的重汇聚深度内继续检查顶层组合输出，并保留独立输出位和互斥选择的判定。详见 [流水输出重汇聚阶段记录](progress/stage-pipelined-output-reconvergence.md)。

## 逐位同步后的顶层多位读取

独立仿真确认，两位编码经过逐位同步后，顶层校验逻辑可能看到源端未发送的组合。CDC-008 已覆盖在同一目的域中直接或经配置范围内流水读取多个源位的顶层输出。详见 [多位输出阶段记录](progress/stage-multibit-output-incoherency.md)。

## Cam2DVI FIFO 读输出寄存器

Cam2DVI 的原始 FIFO 使用 B-SRAM 输出寄存器和读使能控制。候选可分析这个未改动的 FIFO，并保留读时钟域和两种使能模式的输出依赖。该阶段的整板检查记录了 DVI TX、帧缓冲和 DDR3 PHY 的导入问题。详见 [读输出寄存器验证](progress/stage-gowin-registered-fifo.md)。

## Cam2DVI DVI TX 时钟配置

Cam2DVI 的原始 DVI TX 封装已通过外部时钟配置验证。相同的 5:1 频率比在两种约束关系下分别产生 6 条及 0 条跨域路径。该阶段记录了帧缓冲和 DDR3 PHY 的导入缺口。详见 [DVI TX 时钟验证](progress/stage-cam2dvi-dvi-clock-metadata.md)。

## Cam2DVI 视频帧缓冲网表

原始布局布线后网表可从 Gowin 工程显式导入。帧缓冲报告覆盖摄像头到 DMA 和 DMA 到视频输出的存储体跨域。整板显式使用该网表后，DDR3 PHY 仍阻止分析。详见 [帧缓冲网表验证](progress/stage-gowin-frame-buffer-netlist.md)。

## Cam2DVI DDR3 分频器时钟目标

原板 SDC 中 `clk_x1` 的目标现可定位到公开网表里的转义分频器实例。独立用例确认 2.5 ns 输入生成 10 ns DMA 时钟。该阶段记录了整板分析所需的 DDR3 PHY 原语。详见 [时钟引脚验证](progress/stage-gowin-flat-netlist-clock-pins.md)。

## Cam2DVI DDR3 整板网表

可显式选择帧缓冲和 DDR3 PHY 的公开 `.vo`，保留原板约束直接进行整板 CDC 分析。覆盖寄存器归域、DDR 读写时钟来源和存储依赖。严格验收保留校准、时序、协议和原板约束问题。详见 [整板验证](progress/stage-gowin-cam2dvi-ddr3-netlists.md)。

## Arora V PLL 静态时钟路径

候选使用输入时钟追踪分频前旁路、分频后旁路和通道 6 到通道 4 的级联。独立参考时钟之间的跨域仍报告。使用动态或无效频率路径时，严格验收报告未验证的时钟，即使已有显式 SDC 周期。详见 [PLL 路径验证](progress/stage-gowin-pll-static-routes.md)。

## SDC 时钟分组缺失续行

紧随 `set_clock_groups` 的独立 `-group` 行会触发针对续行的告警。整条残缺声明暂停生效，防止全局单组语义隐藏路径或覆盖同源时钟关系。合法分组语义保留。原板约束和对照实验见 [SDC 续行验证](progress/stage-sdc-clock-group-continuation.md)。

## Gowin 原始工程选择网表

CLI 和 Qt 可直接打开原始 `.gprj` 并显式选择同目录、同名的公开 `.vo`。选择保留源文件顺序、约束和综合设置，保存后的 OpenCDC 工程可独立重开。Cam2DVI 整板回归覆盖直接分析和导出后重开。详见 [网表导入验证](progress/stage-gowin-netlist-import.md)。
