# OpenCDC 后续开发计划

更新日期：2026-12-11。接手基线：`a493905`，版本 **0.91.0**。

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

macOS 在桌面收到分析结果前仍接受取消。后台已完成时也会保留上一次结果，新的重跑可正常发布。详见 [结果发布前取消记录](progress/stage-macos-cancel-before-result-publication.md)。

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

## 当前开发与交付范围

当前以本机 macOS ARM64 为开发和验证目标，覆盖 CLI、Qt 桌面版和安装包。其他平台暂停。日常修复和阶段验证保留在本地，GitHub 用于记录大版本。

Strict CDC 策略 9 已补齐输出时钟例外对有效 setup、hold 和端点依赖的判定，并用原始 RGMII 工程验证 DDR 相位限制。详见 [输出时钟例外阶段记录](progress/stage-macos-output-clock-exceptions.md)。

Strict CDC 策略 10 让时钟级路径例外按实际发射和捕获方向生效。CLI、JSON 和桌面时钟矩阵显示各方向的关系。详见 [时钟例外方向阶段记录](progress/stage-macos-directed-clock-exceptions.md)。

建议 SDC 只为双向未知的时钟族配对生成分组，并保留已有时钟关系和最大延迟约束。已用 Chiplab 原工程对比导出和回读结果。详见 [时钟分组建议阶段记录](progress/stage-macos-clock-group-suggestions.md)。

建议约束导出为每个新增时钟分配独立名称，按字面匹配名称中的通配符，并校验保留名称和别名的作用范围。详见 [建议时钟名称阶段记录](progress/stage-macos-clock-suggestion-identities.md)。

Strict CDC 策略 11 将 `get_clocks -include_generated_clocks` 按派生时钟树展开，使路径例外和延迟引用检查使用同一集合。详见 [派生时钟查询阶段记录](progress/stage-macos-generated-clock-query.md)。

Strict CDC 策略 12 验证生成时钟的主时钟是否唯一且到达指定源。复用完整时钟集合与已验证连接，减少时钟域错误归属。详见 [生成时钟主时钟阶段记录](progress/stage-macos-generated-clock-masters.md)。

Strict CDC 策略 13 解释生成时钟的 `-edges` 和 `-edge_shift`，并验证偏移后波形的可用性。详见 [派生时钟波形阶段记录](progress/stage-macos-generated-clock-waveforms.md)。

Strict CDC 策略 14 验证数值生成时钟的 `-duty_cycle`，把已知的占空比和反相波形传递给下游边沿查询。详见 [生成时钟占空比阶段记录](progress/stage-macos-generated-clock-duty.md)。

Strict CDC 策略 15 验证整个主时钟声明，并保留被无效重定义引用的既有时钟。详见 [主时钟波形阶段记录](progress/stage-macos-primary-clock-waveforms.md)。

Strict CDC 策略 16 为 Quartus 生成时钟使用 `-source` 参考点的波形极性，并报告双极性参考歧义。详见 [Quartus 生成时钟参考极性阶段记录](progress/stage-macos-quartus-clock-source-polarity.md)。

Strict CDC 策略 17 支持 Quartus 的 `-phase` 和 `-offset`，并将平移后的波形用于下游生成时钟。详见 [Quartus 相位与时间偏移阶段记录](progress/stage-macos-quartus-clock-phase.md)。

Strict CDC 策略 18 支持 Quartus `get_clock_info` 读取已声明时钟，恢复依赖周期查询的输入延迟约束。详见 [Quartus 时钟查询阶段记录](progress/stage-macos-quartus-clock-info.md)。

Strict CDC 策略 19 修复 Quartus 时钟集合的计数、遍历和成员身份，恢复依赖空集合条件的约束分支。详见 [Quartus 时钟集合阶段记录](progress/stage-macos-quartus-clock-collections.md)。

Strict CDC 策略 20 在 macOS 上支持 Tcl `regexp`，使约束脚本能够使用匹配结果和捕获的层次名称。详见 [SDC 正则匹配阶段记录](progress/stage-macos-sdc-regexp.md)。

Strict CDC 策略 21 统一 Quartus 引脚名称的解析，使脚本可用变量传递由集合查询返回的层次名称。详见 [Quartus 引脚查询阶段记录](progress/stage-macos-quartus-pin-queries.md)。

Strict CDC 策略 22 对 Quartus 引脚的显式位模式返回逐位集合，并把路径例外限制在所选寄存器位。详见 [Quartus 引脚位集合阶段记录](progress/stage-macos-quartus-pin-bits.md)。

Strict CDC 策略 23 在 Quartus 引脚查询中报告缺失的层次路径，并保留模型显式声明的生成引脚别名。详见 [Quartus 引脚别名阶段记录](progress/stage-macos-quartus-pin-aliases.md)。

Strict CDC 策略 24 按 Quartus 的默认、递归和兼容模式解析引脚通配符。详见 [Quartus 引脚搜索阶段记录](progress/stage-macos-quartus-pin-search.md)。

无驱动依赖诊断按源码位置和完整名称输出，便于对比同一工程的多次分析。详见 [诊断排序阶段记录](progress/stage-macos-diagnostic-order.md)。

Strict CDC 策略 25 对重复读取的位级别名环路去重，并报告环路中的连接位置。详见 [别名环路阶段记录](progress/stage-macos-alias-cycles.md)。

Strict CDC 策略 26 将时钟门控和时钟复用的控制信号纳入无驱动依赖与环路检查。详见 [时钟控制覆盖阶段记录](progress/stage-macos-clock-controls.md)。

Strict CDC 策略 27 识别通过连线传入时钟门的常量，修正封锁、直通和反相的时钟状态。详见 [固定时钟门阶段记录](progress/stage-macos-fixed-clock-gates.md)。

Strict CDC 策略 28 区分已停止时钟的同步依赖和仍可改变寄存器状态的异步控制。详见 [停止时钟覆盖阶段记录](progress/stage-macos-inactive-clock-coverage.md)。

Strict CDC 策略 29 支持单比特逻辑与门、逻辑或门的时钟追踪。详见 [单比特逻辑门控阶段记录](progress/stage-macos-logical-clock-gates.md)。

Strict CDC 策略 30 识别跨层次连接的时钟复用器常量数据端，并阻断可选择 X/Z 数据端的路径。详见 [时钟复用器常量数据端阶段记录](progress/stage-macos-clock-mux-arms.md)。

Strict CDC 策略 31 阻断存在未解析分支的复合时钟，同时保留已知分支的 CDC 检查。隐式主时钟和参考引脚需要时钟分支均可解析。详见 [复合时钟分支阶段记录](progress/stage-macos-partial-clock-branches.md)。

Strict CDC 策略 32 在多级时钟门和复用器中传播固定电平，使用可达的时钟分支和实际捕获沿。详见 [多级固定时钟电平阶段记录](progress/stage-macos-nested-clock-levels.md)。

Strict CDC 策略 33 要求推断分频有唯一已解析的源沿，保留主时钟未知时的跨域路径，并按显式指定的主时钟校验周期。详见 [分频主时钟阶段记录](progress/stage-macos-divider-master-ambiguity.md)。

Strict CDC 策略 34 将停钟寄存器的已知固定输出传播至下游时钟。异步控制和未知上电电平造成的追踪缺口会保留在报告中。详见 [停钟寄存器输出阶段记录](progress/stage-macos-stopped-register-clock-outputs.md)。

Strict CDC 策略 35 在异步复位依赖和释放校验中复用已证明的固定电平，保留可达复位的原始约束端点。详见 [异步复位覆盖阶段记录](progress/stage-macos-inactive-async-resets.md)。

Strict CDC 策略 36 在写使能与同步复位的依赖检查中复用已证明的电平，保留真实的数据和复位跨域路径。详见 [固定同步控制阶段记录](progress/stage-macos-fixed-synchronous-controls.md)。

Strict CDC 策略 37 对恒定有效的同步复位追踪实际加载的数据，并保留首次复位可能造成的下游跨域。详见 [恒定有效同步复位阶段记录](progress/stage-macos-asserted-synchronous-resets.md)。

Strict CDC 策略 38 将已证明固定选择的数据复用器按实际输入追踪，保留有效的直接跨域和无驱动诊断。VHDL 导入同时修复 Synopsys 数值包中不同位宽向量的相等和不等比较。详见 [固定数据复用器阶段记录](progress/stage-macos-fixed-data-muxes.md)。

Strict CDC 策略 39 去除已被固定阻塞电平遮蔽的 AND/OR 数据依赖，并保留关闭数据链上的原始异步复位检查。详见 [固定数据门阶段记录](progress/stage-macos-fixed-data-gates.md)。

Strict CDC 策略 40 将已证明的向量逻辑和归约结果用于数据、复用选择和时钟追踪。厂商模型占位量的证明边界同时适用于时钟和寄存器控制。详见 [向量逻辑和归约阶段记录](progress/stage-macos-vector-boolean-controls.md)。

Strict CDC 策略 41 追踪向量逻辑和归约中的单一有效时钟来源及其极性，涵盖门控时钟、生成时钟和参考引脚。详见 [归约时钟转发阶段记录](progress/stage-macos-forwarded-reduction-clocks.md)。

Strict CDC 策略 42 识别归约与向量逻辑中的唯一门控时钟输入，继续检查有效控制，保留歧义与非二值时钟的未解析状态。详见 [归约时钟门控阶段记录](progress/stage-macos-gated-reduction-clocks.md)。

Strict CDC 策略 43 对运行时 XOR/XNOR 和归约 XOR 时钟保留已知来源的两个捕获沿。诊断指出控制翻转也能触发捕获，时序例外继续按全部可达边沿检查。详见 [异或时钟极性阶段记录](progress/stage-macos-dynamic-clock-polarity.md)。

Strict CDC 策略 44 检查经条件选择或与或门送往同一寄存器的正反相时钟，并识别互补多路选择器选择端上的有效时钟。详见 [复合时钟极性阶段记录](progress/stage-macos-composite-clock-polarity.md)。

Strict CDC 策略 45 保留由动态极性源派生的时钟及名义频率，并让相对上游主时钟的未知关系继续进入跨域检查。边沿约束及 Tcl 查询使用可验证的波形。详见 [生成时钟源极性阶段记录](progress/stage-macos-generated-source-polarity.md)。

Strict CDC 策略 46 阻止 Tcl 条件在时钟周期尚不可用时应用可能错误的分支约束，并保留受影响的跨域路径。详见 [Tcl 周期条件阶段记录](progress/stage-macos-tcl-deferred-condition.md)。

Strict CDC 策略 47 将待解析周期保留在 Tcl 字符串、列表和过程实参中，并安全处理依赖该值的索引、计数器和脚本。详见 [Tcl 待解析值阶段记录](progress/stage-macos-tcl-deferred-value.md)。

Strict CDC 策略 48 拒绝依赖待解析周期的时钟和端点选择，防止占位文本命中实际对象并掩盖跨域路径。详见 [Tcl 待解析选择器阶段记录](progress/stage-macos-tcl-deferred-selector.md)。

Strict CDC 策略 49 在时钟分析后解析依赖周期的最大延时限值。无有效限值的例外保留端点记录和未确认的跨域关系。详见 [待解析最大延时阶段记录](progress/stage-macos-deferred-max-delay.md)。

macOS 构建增加了最大延时限值视图和可导出的明细，支持从应用直达约束源行。重复的待解析限值告警按源位置汇总。详见 [最大延时报告阶段记录](progress/stage-macos-max-delay-report.md)。

Strict CDC 策略 50 要求 `get_clocks -filter` 的周期比较使用已验证的周期。依赖名义周期的时钟组和路径例外保留相应的未知跨域关系。详见 [时钟周期过滤阶段记录](progress/stage-macos-verified-clock-period-filters.md)。

Strict CDC 策略 51 将局部 `get_cells -regexp` 限定在当前实例内，避免局部假路径约束误覆盖实例之外的跨域连接。详见 [局部时序约束阶段记录](progress/stage-macos-scoped-cell-regexp.md)。

Strict CDC 策略 52 在执行 `read_xdc` 前核验显式作用域，支持按模块与相对实例共同选定作用域。详见 [XDC 导入作用域阶段记录](progress/stage-macos-read-xdc-scope.md)。

Strict CDC 策略 53 检测重复进入仍在执行的约束文件，并让 `read_xdc` 与 `source` 共用嵌套上限。详见 [约束文件加载阶段记录](progress/stage-macos-constraint-includes.md)。

Strict CDC 策略 54 在时钟关系计算前排除成员重叠的时钟组，并对旧版 `-allow_paths` 生成未支持的选项诊断。详见 [时钟组验证阶段记录](progress/stage-macos-clock-group-validation.md)。

Strict CDC 策略 55 对同时被异步组和互斥组覆盖的时钟对保留未知关系，并指出冲突约束的位置。详见 [时钟组冲突阶段记录](progress/stage-macos-clock-group-conflicts.md)。

建议 SDC 根据 RTL 或已有模型确定生成时钟分频比，并将分频或波形待确认的时钟族留待人工复核。详见 [分频建议阶段记录](progress/stage-macos-verified-divider-suggestions.md)。

在主时钟波形和分频寄存器上电值已知时，建议 SDC 可导出生成时钟的明确边沿，包括直接下降沿触发的分频。详见 [生成时钟波形阶段记录](progress/stage-macos-divider-waveform-suggestions.md)。

反相时钟引脚的分频建议可引用唯一的物理主时钟源，并保留主时钟相对边沿。详见 [反相分频阶段记录](progress/stage-macos-inverted-divider-suggestions.md)。

Strict CDC 策略 56 将可由异步寄存器控制改变的分频时钟与主时钟的关系标为未知，保留相应跨域路径。详见 [异步分频控制阶段记录](progress/stage-macos-divider-async-control.md)。

Strict CDC 策略 57 将使能时序无法确认的隐式门控输出建为独立捕获域，保留可能由门控变化触发的跨域路径。详见 [门控时钟边沿阶段记录](progress/stage-macos-clock-gate-edges.md)。

Strict CDC 策略 58 检查显式生成时钟目标的门控使能。门控时序无法确认时保留跨域路径，Tcl 条件和周期筛选采用已验证的周期。详见 [生成时钟门控阶段记录](progress/stage-macos-declared-clock-gates.md)。

Strict CDC 策略 59 检查显式时钟声明的固定电平目标，恢复停止时钟语义并保留异步控制覆盖。详见 [固定目标时钟声明阶段记录](progress/stage-macos-stopped-declared-clocks.md)。

Strict CDC 策略 60 保留显式时钟目标中的 X/Z 覆盖缺口，按可验证的活动目标确定声明时序。详见 [非二值时钟目标阶段记录](progress/stage-macos-nonbinary-clock-targets.md)。

Strict CDC 策略 61 保留由 RTL 时钟复用器选择变化触发的捕获。共享同一物理复用器输出的寄存器使用同一个域。详见 [时钟复用选择边沿阶段记录](progress/stage-macos-clock-mux-selection.md)。

Strict CDC 策略 62 将复用输出的时钟对象查询绑定到物理捕获域，修正分组、路径例外、I/O 延时和生成时钟主时钟选择的作用范围。详见 [复用时钟对象查询阶段记录](progress/stage-macos-clock-mux-object-queries.md)。

Strict CDC 策略 63 在同步假定下保留已知时序不确定的寄存器跨域和输出跨域，并标记待复核路径。详见 [时钟关系假定阶段记录](progress/stage-macos-sync-policy-clock-hazards.md)。

Strict CDC 策略 64 在同一连接已有异步代表路径时，仍单列需要复核的其他捕获时钟对和未覆盖边沿。详见 [多时钟对跨域阶段记录](progress/stage-macos-alternate-clock-pairs.md)。

Strict CDC 策略 65 对无时钟归属的外部异步复位检查每个已解析捕获边沿。详见 [外部复位边沿阶段记录](progress/stage-macos-external-reset-capture-edges.md)。

Strict CDC 策略 66 保留有发射时钟的异步复位的各捕获边沿和时钟关系。详见 [有时钟复位边沿阶段记录](progress/stage-macos-clocked-reset-capture-edges.md)。

Strict CDC 策略 67 在捕获时钟显示名有歧义时，按实际时钟和边沿匹配异步复位指纹。详见 [复位豁免阶段记录](progress/stage-macos-reset-waiver-clock-identity.md)。

Strict CDC 策略 68 对异步复位组的接收端豁免核对全部成员，包括报告预览之外的寄存器。详见 [复位组豁免阶段记录](progress/stage-macos-reset-waiver-destinations.md)。

Strict CDC 策略 69 将达到最低同步级数前的寄存器读出单列为 CDC-002，使其在输入组合逻辑豁免后继续参与验收。详见 [同步器中间级扇出阶段记录](progress/stage-macos-intermediate-sync-fanout.md)。

Strict CDC 策略 70 按项目设置检查单比特路径和已识别的多比特同步链的级数。明确允许一级时，仍独立检查脉冲和协议。详见 [同步级数阶段记录](progress/stage-macos-configured-sync-depth.md)。

Strict CDC 策略 71 按控制信号的实际寄存器位和已达到的级数判断数据限定，并检查握手应答和 FIFO 指针的级数。详见 [控制信号级数阶段记录](progress/stage-macos-qualifier-depth.md)。

Strict CDC 策略 72 按实际引脚依赖检查派生握手应答，避免不连续的读取范围误关联请求位。详见 [应答依赖阶段记录](progress/stage-macos-exact-acknowledge.md)。

Strict CDC 策略 73 按读控制实际依赖的寄存器位匹配 FIFO 指针。详见 [FIFO 指针依赖阶段记录](progress/stage-macos-fifo-pointer-dependencies.md)。

Strict CDC 策略 74 追踪异步 FIFO 读选择和地址的具体引脚路径，区分同一寄存器中的控制与数据依赖。详见 [FIFO 读选择阶段记录](progress/stage-macos-fifo-read-select.md)。

Strict CDC 策略 75 按实际引脚角色匹配数据限定，对分组数据路径核对每个接收位的限定证据。详见 [数据限定覆盖阶段记录](progress/stage-macos-qualifier-coverage.md)。

Strict CDC 策略 76 校验多路选择的数据分支，保留有组合绕行路径的 CDC-003。详见 [组合分支限定阶段记录](progress/stage-macos-qualifier-branches.md)。

Strict CDC 策略 77 按实际放行极性验证单比特限定，并识别来自同一同步请求的延迟采样。详见 [数据限定极性阶段记录](progress/stage-macos-qualifier-polarity.md)。

Strict CDC 策略 78 按控制表达式实际使用的位区分单比特放行和多位比较。详见 [同步总线控制阶段记录](progress/stage-macos-qualifier-vector-bits.md)。

Strict CDC 策略 79 在等于和不等于比较由已知位决定时，按比较的固定结果追踪时钟和数据。详见 [固定比较阶段记录](progress/stage-macos-fixed-comparisons.md)。

Strict CDC 策略 80 按 SystemVerilog 通配比较的有效模式位追踪控制条件。详见 [通配比较阶段记录](progress/stage-macos-wildcard-comparisons.md)。

Strict CDC 策略 81 在解析实例连线后继续验证 SystemVerilog 通配模式，按证明后的结果追踪时钟与数据。详见 [跨实例通配比较阶段记录](progress/stage-macos-connected-wildcards.md)。

Strict CDC 策略 82 按 `casez` 和 `casex` 各自的规则选择 Verilog 分支，排除对应通配位置的驱动依赖。详见 [Verilog 通配分支阶段记录](progress/stage-macos-case-matching.md)。

Strict CDC 策略 83 在四态 `casez` 的输入经实例连线解析为 X 时，使用原始条件检查有效的分支和跨域路径。详见 [casez 覆盖阶段记录](progress/stage-macos-casez-coverage.md)。

Strict CDC 策略 84 在普通 Verilog `case`、`===` 和 `!==` 中保留四态精确匹配，按解析后的 X 或 Z 决定数据和时钟分支。详见 [四态精确比较阶段记录](progress/stage-macos-exact-case.md)。

Strict CDC 策略 85 保留普通异步复位比较在 X/Z 下的激活语义，并按解析结果检查停钟状态和复位释放。详见 [精确异步复位阶段记录](progress/stage-macos-exact-async-reset.md)。

Strict CDC 策略 86 按已证实激活的异步复位排除不可达的时钟写入，并保留复位事件和异步加载覆盖。详见 [恒定激活异步复位阶段记录](progress/stage-macos-asserted-async-reset.md)。

Strict CDC 策略 87 按位验证恒定激活异步复位下的上电值，避免把已证明固定的输出当作动态时钟或跨域源。详见 [异步复位上电值阶段记录](progress/stage-macos-reset-invariant.md)。

Strict CDC 策略 88 在整个寄存器输出已证明固定时，从 CDC 报告与诊断中排除被恒定激活分支遮蔽的低优先级异步复位。详见 [异步复位优先级阶段记录](progress/stage-macos-shadowed-async-reset.md)。

Strict CDC 策略 89 在 Verilog 和 VHDL 中保留异步分支未写寄存器位的保持条件。详见 [部分异步复位阶段记录](progress/stage-macos-partial-async-reset.md)。

Strict CDC 策略 90 将未写入寄存器位的异步保持条件用于低优先级复位路径。详见 [异步保持优先级阶段记录](progress/stage-macos-async-hold-priority.md)。

Strict CDC 策略 91 将异步分支中写回同一位的赋值识别为保持，并保留跨位加载诊断。详见 [显式异步保持阶段记录](progress/stage-macos-explicit-async-hold.md)。

Strict CDC 策略 92 按位验证恒定激活的同步复位是否保持上电值，并检查可达的异步加载。详见 [同步复位固定值阶段记录](progress/stage-macos-sync-reset-invariant.md)。

Strict CDC 策略 93 按位验证数据写入是否保持二进制上电值，保留 IP 模型活动和仍可能改变输出的依赖。详见 [寄存器数据固定值阶段记录](progress/stage-macos-register-data-invariant.md)。

Strict CDC 策略 94 对执行到的模式及传播约束记录源位置，并在其影响尚未验证时阻断验收与相关 SDC 建议。详见 [时钟约束覆盖阶段记录](progress/stage-macos-unmodeled-clock-constraints.md)。

Strict CDC 策略 95 按 Tcl 求值后的集合识别时序例外，验证单侧及多时钟路径的实际覆盖。详见 [时序例外端点阶段记录](progress/stage-macos-tcl-exception-endpoints.md)。

Strict CDC 策略 96 按实际位依赖和时钟对合并时序例外的覆盖。详见 [多位路径例外覆盖阶段记录](progress/stage-macos-combined-data-exceptions.md)。

联合时序例外按位索引稀疏的源和目的选择器，降低宽总线的检查开销。实测结果见 [联合时序例外性能阶段记录](progress/stage-macos-index-joint-data-exceptions.md)。

Strict CDC 策略 97 逐条校验复合时序例外的豁免范围。详见 [复合时序例外豁免阶段记录](progress/stage-macos-compound-exception-waivers.md)。

Strict CDC 策略 98 拒绝项目内重复编号的全部豁免定义并报告其位置。详见 [项目豁免编号阶段记录](progress/stage-macos-project-waiver-identity.md)。

Strict CDC 策略 99 校验 `all_clocks` 的参数，并在 Tcl 列表和约束中使用查询执行时已声明的时钟对象。详见 [时钟集合阶段记录](progress/stage-macos-all-clocks-collection.md)。

Strict CDC 策略 100 使用已确认的 `get_clocks` 成员处理 Tcl 列表，并阻断依赖未解析集合的控制流。详见 [时钟查询成员阶段记录](progress/stage-macos-tcl-clock-query-members.md)。

Strict CDC 策略 101 在 Tcl 的端点时钟查询中复用时钟模型的连接与周期证明。详见 [Tcl 时钟追踪阶段记录](progress/stage-macos-tcl-clock-topology.md)。

Strict CDC 策略 102 将已验证的厂商模型属性用于 Tcl 端点时钟过滤，并保存 XCI 模型来源。详见 [端点时钟过滤阶段记录](progress/stage-macos-tcl-clock-filters.md)。

Strict CDC 策略 103 导入声明式 PCIe IP 配置的 user_clk 周期，并保留不透明 IP 边界的验收诊断。详见 [PCIe 用户时钟阶段记录](progress/stage-macos-pcie-user-clock-config.md)。

Strict CDC 策略 104 将已验证的模型周期提供给 Tcl 的数值条件，重新核对时钟名称及物理源，并继续报告无法确认的条件。详见 [Tcl 周期条件阶段记录](progress/stage-macos-tcl-confirmed-period.md)。

Strict CDC 策略 105 在延迟求值的时钟集合中保留未确定成员。最大延时只有在成员和周期均能确定时才生效。详见 [最大延时时钟集合阶段记录](progress/stage-macos-tcl-filtered-period-proof.md)。

Strict CDC 策略 106 在 I/O 延迟设定参考时钟时核对筛选成员是否确定，并保留先前的有效约束。详见 [I/O 延迟参考时钟阶段记录](progress/stage-macos-io-delay-clock-filter-proof.md)。

Strict CDC 策略 107 在时钟分组中保留筛选得到的可能成员，检查潜在重叠，并只应用能确定的时钟对关系。详见 [时钟分组筛选阶段记录](progress/stage-macos-clock-group-member-proof.md)。

Strict CDC 策略 108 在潜在重叠分组影响的时钟对上保留 CDC 检查，并复用同一主时钟的成员判定。详见 [分组重叠与继承阶段记录](progress/stage-macos-clock-group-overlap-safety.md)。

Strict CDC 策略 109 校验 I/O 延迟在物理时钟端点和参考引脚上的完整追踪证据。详见 [I/O 延迟参考沿阶段记录](progress/stage-macos-io-reference-edge-proof.md)。

Strict CDC 策略 110 校验生成时钟源引脚和主时钟物理查询的追踪证据。详见 [生成时钟源追踪阶段记录](progress/stage-macos-generated-clock-source-proof.md)。

Strict CDC 策略 111 在时钟分组和时序例外中检查物理时钟成员，保留无法确定是否排除的跨域路径。详见 [时序约束物理查询阶段记录](progress/stage-macos-timing-clock-query-proof.md)。

Strict CDC 策略 112 保留 Tcl 时钟查询的未知值，避免错误执行分组、例外或循环中的其他约束。详见 [Tcl 时钟查询结果阶段记录](progress/stage-macos-tcl-query-result-proof.md)。

Strict CDC 策略 113 单独列出未核验的 Tcl 约束，提供消息和源位置导航，并将受影响的时钟建议保留为人工复核。详见 [Tcl 约束审查阶段记录](progress/stage-macos-tcl-constraint-review.md)。

Strict CDC 策略 114 让 Quartus 集合命令使用已确认的时钟成员，校验混合列表并保留带空格的名称。详见 [Tcl 集合身份阶段记录](progress/stage-macos-tcl-confirmed-collections.md)。

Strict CDC 策略 115 保留 Tcl 时钟对象的声明身份，核对重定义后使用的旧集合、时钟分组与时序限值。详见 [时钟声明身份阶段记录](progress/stage-macos-tcl-clock-declaration-identity.md)。

Strict CDC 策略 116 保留失效 Tcl 时钟分组影响的跨域路径，包括单组补集和工程假定同步的情况。详见 [失效时钟分组阶段记录](progress/stage-macos-tcl-stale-clock-groups.md)。

Strict CDC 策略 117 保留物理时钟查询求值时的成员，核对后续引脚约束与同名覆盖。详见 [物理时钟查询阶段记录](progress/stage-macos-tcl-physical-clock-identity.md)。

Strict CDC 策略 118 在延迟筛选或展开派生时钟时保留已确认的物理时钟成员。尚未确认的端点仍在建域后解析。详见 [延迟物理时钟查询阶段记录](progress/stage-macos-tcl-deferred-physical-seeds.md)。

Strict CDC 策略 119 保留名称查询执行时可见的 SDC 声明范围，继续在建域后解析推导时钟。详见 [名称查询阶段记录](progress/stage-macos-tcl-named-clock-snapshots.md)。

Strict CDC 策略 120 保留失效时钟声明的原始物理目标。即使旧名称已被其他时钟复用，原目标上可能受分组影响的跨域路径仍参与分析。详见 [失效声明物理目标阶段记录](progress/stage-macos-tcl-stale-declaration-sources.md)。

Strict CDC 策略 121 在待解析的时钟分组筛选中分别检查失效声明和现有时钟的属性。详见 [失效时钟筛选阶段记录](progress/stage-macos-tcl-stale-clock-filter-origins.md)。

Strict CDC 策略 122 为已确认的厂商模型时钟保留查询端点和验证过的属性，修复 BUFR 输出替换后的分组漏报。详见 [模型时钟查询端点阶段记录](progress/stage-macos-tcl-modeled-clock-endpoints.md)。

Strict CDC 策略 123 为显式声明时钟保留各成员实际匹配的物理查询端点，修复源声明和下游时钟分别替换时的分组漏报。详见 [显式时钟查询端点阶段记录](progress/stage-macos-tcl-declared-clock-endpoints.md)。

Strict CDC 策略 124 在物理时钟集合中合并确认同一时钟的端点，避免重复成员造成验收误报，并改善大集合的解析耗时。详见 [时钟端点去重阶段记录](progress/stage-macos-clock-endpoint-scaling.md)。

Strict CDC 策略 125 让 `add_to_collection` 按已确认的时钟身份合并独立查询，直接用于 I/O 延时并保留失效声明的端点证据。详见 [时钟集合合并阶段记录](progress/stage-macos-tcl-clock-union-members.md)。

Strict CDC 策略 126 在时钟模型完成后解析 I/O 延时的合并选择，核对唯一的参考时钟。详见 [I/O 延时参考时钟阶段记录](progress/stage-macos-tcl-deferred-io-clock-union.md)。

Strict CDC 策略 127 报告时序例外中无法确认的时钟筛选成员，同时按已确认的成员应用例外。详见 [时序例外筛选阶段记录](progress/stage-macos-tcl-exception-uncertain.md)。

Strict CDC 策略 128 在合并同组候选后区分未解析的筛选成员与空查询，消除同组已确认时钟的误报。详见 [时钟分组成员确认阶段记录](progress/stage-macos-tcl-group-undecided-union.md)。

Strict CDC 策略 129 允许在合并周期查询时忽略已确认为空的物理时钟筛选，修复有效最大延时被跳过的问题。详见 [最大延时周期查询阶段记录](progress/stage-macos-tcl-period-empty-members.md)。

Strict CDC 策略 130 在应用 I/O 延时前核验待求值的数值表达式，保留先前有效约束和跨域。详见 [I/O 延时数值核验阶段记录](progress/stage-macos-deferred-io-delay-value.md)。

Strict CDC 策略 131 按 XDC 或 Quartus 的适用检查核对无参考时钟的 I/O 延迟，避免误报已被端口例外完整覆盖的单一检查。详见 [端口例外检查阶段记录](progress/stage-macos-unreferenced-io-checks.md)。

Strict CDC 策略 132 在别名追踪前核对时序例外的顶层端口方向，防止输出端口被误当作内部寄存器的启动点。详见 [时序例外端口方向阶段记录](progress/stage-macos-exception-port-direction.md)。

Strict CDC 策略 133 在映射寄存器位前核验时序例外的引脚角色，防止数据或控制输入被扩大为 Q 输出的例外。详见 [时序例外寄存器引脚阶段记录](progress/stage-macos-exception-register-pin-roles.md)。

Strict CDC 策略 134 在匹配实例引脚例外时保留实际信号分支，恢复由同源旁支或重汇聚造成的跨域。详见 [实例引脚例外范围阶段记录](progress/stage-macos-instance-pin-exception-scope.md)。

Strict CDC 策略 135 在解析物理时钟查询时识别没有寄存器负载的声明目标，并沿导线别名停在最近的时钟声明。详见 [时钟声明别名阶段记录](progress/stage-macos-declared-clock-alias-targets.md)。

Strict CDC 策略 136 按物理目标核验生成时钟的主时钟，修正固定电平或非二值分支误建立同步关系的问题。详见 [生成时钟主时钟阶段记录](progress/stage-macos-generated-master-unusable-targets.md)。

Strict CDC 策略 137 检测主时钟依赖循环，保留受影响的跨域路径并定位循环中的约束。详见 [主时钟依赖循环阶段记录](progress/stage-macos-generated-master-cycles.md)。

Strict CDC 策略 138 将无有效主时钟的状态传递到所有依赖时钟，保留原先被误判为同步的跨域。详见 [主时钟缺失传播阶段记录](progress/stage-macos-generated-master-invalid-ancestry.md)。

Strict CDC 策略 139 在展开派生时钟集合时保留无效主时钟链造成的成员不确定性，防止分组或时序例外误用。详见 [派生时钟集合展开阶段记录](progress/stage-macos-generated-clock-expansion-unavailable.md)。

Strict CDC 策略 140 保留受未解析时钟级例外影响的未知方向，包括启用同步假定的项目。详见 [时钟级例外方向阶段记录](progress/stage-macos-clock-exception-assume-sync.md)。

Strict CDC 策略 141 按边沿和检查类型保留未解析时钟例外影响的寄存器与输出跨域。详见 [时钟边沿例外阶段记录](progress/stage-macos-scoped-clock-exception-assume-sync.md)。

Strict CDC 策略 142 按实际数据依赖保留未解析端点例外影响的寄存器位和输出，避免同源旁支扩大例外范围。详见 [端点例外阶段记录](progress/stage-macos-mixed-endpoint-exception.md)。

Strict CDC 策略 143 在同步假定下保留已确认端点例外覆盖的寄存器跨域，按位核对 setup 和 hold 的联合覆盖。详见 [已确认端点例外阶段记录](progress/stage-macos-confirmed-endpoint-exception.md)。

Strict CDC 策略 144 保留同一总线各位的端点例外依据，按捕获位隔离路径指纹豁免。详见 [总线端点依据阶段记录](progress/stage-macos-endpoint-evidence-split.md)。

Strict CDC 策略 145 按捕获位绑定实际发射依赖，防止相同总线宽度下的连线改动误用旧指纹豁免。详见 [端点依赖指纹阶段记录](progress/stage-macos-endpoint-dependency-fingerprint.md)。

Strict CDC 策略 146 将逐位依赖指纹应用于常规总线数据跨域，改线后需重新核对原豁免。详见 [总线依赖指纹阶段记录](progress/stage-macos-bus-dependency-fingerprint.md)。

Strict CDC 策略 147 按实际位依赖生成整组输出跨域指纹，名称选择器必须覆盖整组。详见 [输出跨域豁免阶段记录](progress/stage-macos-output-waiver-scope.md)。

Strict CDC 策略 148 按复位位依赖、复位值和全部接收端生成异步复位组指纹。详见 [异步复位豁免阶段记录](progress/stage-macos-reset-waiver-dependencies.md)。

Strict CDC 策略 149 按各报告行实际覆盖的全部时钟对和边沿生成寄存器数据和控制跨域指纹。详见 [寄存器路径时钟范围阶段记录](progress/stage-macos-clock-pair-fingerprint.md)。

Strict CDC 策略 150 按实际使能与同步复位的控制位和复位值生成路径指纹。详见 [寄存器控制依赖阶段记录](progress/stage-macos-control-dependency-fingerprint.md)。

Strict CDC 策略 151 拒绝字段重复的豁免 JSON，分析和编辑共用校验。详见 [重复豁免字段阶段记录](progress/stage-macos-waiver-json-uniqueness.md)。

Strict CDC 策略 152 在分析前拒绝重复字段和越界的工程清单设置。详见 [工程清单校验阶段记录](progress/stage-macos-project-json-integrity.md)。

豁免审计遇到 HDL 或约束分析错误时返回 1，并保留原始诊断。详见 [豁免审计阶段记录](progress/stage-macos-waiver-audit-analysis-errors.md)。

命令行先检查分析报告和豁免审计的导出路径，避免覆盖已知工程输入或同次导出的其他报告。详见 [导出路径冲突阶段记录](progress/stage-macos-report-output-overlap.md)。

macOS 命令行按照目标卷的文件名规则检查尚未创建的导出路径，包括大小写和 Unicode 别名。详见 [macOS 卷文件名检查阶段记录](progress/stage-macos-report-volume-aliases.md)。

命令行在报告文件成功关闭后确认导出，写入或创建目录失败时返回 2 并指出路径。详见 [报告写入错误阶段记录](progress/stage-macos-report-write-errors.md)。

macOS 命令行在同目录完成普通报告写入后再发布，避免失败的导出破坏旧报告。详见 [报告原子替换阶段记录](progress/stage-macos-atomic-report-files.md)。

macOS 工程清单和豁免文件共用原子写入。OpenCDC 对同一豁免文件的修改按顺序执行。详见 [工程和豁免保存阶段记录](progress/stage-macos-atomic-project-waiver-saves.md)。

macOS 首次将豁免文件加入工程时先暂存两份文件，工程清单发布失败时恢复豁免。详见 [豁免附件保存阶段记录](progress/stage-macos-waiver-attachment-rollback.md)。

macOS 在豁免附件发布前记录待完成状态。进程被强制终止后，重开工程可以补齐清单或丢弃未发布的暂存。详见 [豁免附件中断恢复阶段记录](progress/stage-macos-waiver-attachment-recovery.md)。

macOS 的新恢复日志记录文件系统 UUID，原卷重新挂载到原路径后可继续核对并恢复。详见 [重新挂载后的豁免恢复阶段记录](progress/stage-macos-waiver-remount-recovery.md)。

macOS 工程保存会保护待恢复日志。桌面端保存回已打开的工程前，还会核对清单版本。详见 [工程清单写入保护阶段记录](progress/stage-macos-manifest-write-guard.md)。

macOS 可以原子替换单链接的 APFS 压缩工程和报告。写入失败时保留旧文件及其压缩状态。详见 [压缩文件保存阶段记录](progress/stage-macos-compressed-manifest-save.md)。

macOS 桌面端的报告、建议约束和示意图导出共用 CLI 的路径检查，保护分析输入和另存后的工程。详见 [桌面导出保护阶段记录](progress/stage-macos-desktop-export-protection.md)。

macOS 桌面端对普通报告按文件暂存并原子发布，写入失败时保留之前的文件。详见 [桌面报告写入保护阶段记录](progress/stage-macos-atomic-desktop-exports.md)。

macOS CLI 和桌面端先暂存整组普通 CSV。发布任一表失败时回滚已发布的表。详见 [CSV 分组发布阶段记录](progress/stage-macos-csv-batch-publication.md)。

macOS 在发布可回滚的 CSV 批次前记录各表状态。下次向同一目录导出时会先恢复中断的批次。详见 [CSV 中断恢复阶段记录](progress/stage-macos-csv-interruption-recovery.md)。

macOS 新增单独的 CSV 恢复命令和桌面菜单，可在工程暂不可用时恢复报告。详见 [独立恢复阶段记录](progress/stage-macos-standalone-csv-recovery.md)。

macOS CSV 恢复记录会绑定原输出目录和卷身份，原目录移动或重新挂载后仍可恢复。详见 [目录迁移恢复阶段记录](progress/stage-macos-csv-recovery-relocation.md)。

报告导出保护扩展到加载工程时实际读取的间接配置文件和嵌套文件清单。详见 [配置输入保护阶段记录](progress/stage-macos-report-configuration-inputs.md)。

报告导出也会保护分析阶段实际读取的 IP 元数据和模型文件。详见 [IP 输入保护阶段记录](progress/stage-macos-report-ip-metadata.md)。

Vivado 自定义 IP 仓库在重新分析时会重新读取组件描述，便于在桌面端直接验证更新或移动后的 IP。详见 [IP 仓库刷新阶段记录](progress/stage-macos-ip-repository-refresh.md)。

分析中途失败时，报告仍会保护前端已经读取的 HDL 源文件和 Verilog 头文件。详见 [HDL 输入保护阶段记录](progress/stage-macos-report-hdl-inputs.md)。

macOS 桌面层次树使用 Qt 模型按需读取行内容，缩短大型设计的界面就绪时间。详见 [层次树性能阶段记录](progress/stage-macos-hierarchy-model.md)。

桌面层次树按实例及其子树筛选 CDC 端点，支持从任一目的实例定位合并显示的异步复位路径。详见 [实例筛选阶段记录](progress/stage-macos-instance-cdc-filter.md)。

桌面层次树的 CDC 路径数和问题数覆盖成组复位的所有目的实例，并在共同父级对同一路径去重。详见 [层次树目的端统计阶段记录](progress/stage-macos-hierarchy-destination-counts.md)。

macOS 桌面保存工程时会检查实际写入目标，保护草稿、当前工程和上次分析使用的输入。详见 [工程保存输入保护阶段记录](progress/stage-macos-project-save-input-guard.md)。

macOS 通过跨目录符号链接打开和保存原生工程时，以实际清单所在目录解析和写入相对路径。详见 [工程链接路径阶段记录](progress/stage-macos-manifest-link-relative-paths.md)。

macOS 报告导出同时保护分析时和另存时记录的实际清单。符号链接改向后，两份已记录的清单仍受保护。详见 [清单快照导出保护阶段记录](progress/stage-macos-report-manifest-snapshot.md)。

macOS 对嵌套文件清单和厂商间接配置同时保留入口路径与已读目标。链接改向后，无需先重跑即可保护新目标。详见 [配置链接导出保护阶段记录](progress/stage-macos-report-config-links.md)。

macOS 通过多层符号链接打开原生工程时，会检查并恢复沿途各入口和实际清单的中断豁免事务。详见 [链接工程豁免恢复阶段记录](progress/stage-macos-linked-waiver-recovery.md)。

macOS 桌面端通过多层符号链接保存工程时，会锁定并复查整条链接链。中间入口有待恢复的豁免事务时，工程保存会停止。详见 [链接工程保存保护阶段记录](progress/stage-macos-linked-project-save-guard.md)。

桌面端编辑或删除豁免前会核对选中条目及其文件，避免覆盖外部更改。详见 [豁免编辑冲突阶段记录](progress/stage-macos-stale-waiver-edits.md)。

桌面端保存豁免变更后会清除旧的分析结果。取消自动分析时，豁免仍保存在文件中，重跑后可查看最新结果。详见 [豁免重跑取消阶段记录](progress/stage-macos-waiver-cancel-refresh.md)。

桌面端发布新分析结果时会刷新当前显示的源码。文件内容变化后清除旧行高亮，用户可用新诊断定位。详见 [源码窗格刷新阶段记录](progress/stage-macos-source-refresh.md)。

macOS 桌面端的 Run/F5 会先重读当前原生工程清单。清单变更后按新配置分析，读取失败时显示诊断并清除旧结果。详见 [重读工程清单阶段记录](progress/stage-macos-manifest-run-refresh.md)。

桌面端在分析期间收到关闭或退出请求时，会显示取消状态并保持窗口响应，分析停止后关闭。详见 [分析期间退出阶段记录](progress/stage-macos-close-running-analysis.md)。

桌面 CDC 路径筛选会同步更新表格选择、详情和示意图。筛选结果为空时停止导出示意图。详见 [路径筛选与示意图阶段记录](progress/stage-macos-sync-path-selection.md)。

桌面 CDC 路径详情中的源码链接可以定位含中文、空格及 URL 特殊字符的文件。详见 [源码链接阶段记录](progress/stage-macos-source-link-paths.md)。

桌面端从违规、实例或 Strict CDC 报告导航到路径时，会重新打开已关闭的 CDC Paths 面板。详见 [路径面板导航阶段记录](progress/stage-macos-reveal-path-dock.md)。

桌面端的违规和豁免列表会根据筛选结果更新选中项和操作按钮。筛选结果为空时清除旧详情及隐藏选择。详见 [筛选与复核操作阶段记录](progress/stage-macos-filtered-review-controls.md)。

macOS 桌面端正常关闭时会保存窗口和面板布局，下次启动时恢复。详见 [窗口布局阶段记录](progress/stage-macos-restore-window-layout.md)。

macOS 桌面端可从 View 菜单恢复默认面板布局。详见 [恢复默认面板阶段记录](progress/stage-macos-reset-panel-layout.md)。

macOS 桌面端可从 File 菜单重开最近使用的工程，也会恢复 Gowin 工程的网表选择。详见 [最近打开工程阶段记录](progress/stage-macos-recent-projects.md)。

macOS 桌面端可在当前源码中按字面查找信号名或文本，支持区分大小写和前后循环定位。详见 [源码查找阶段记录](progress/stage-macos-source-search.md)。

macOS 桌面端支持将单个工程文件拖入源码窗格，使用现有流程打开并分析。详见 [工程拖放阶段记录](progress/stage-macos-project-drop.md)。

macOS 桌面端可从 CDC 路径详情返回源端或目的端实例，成组复位的所有目的实例均可查找。详见 [路径端点导航阶段记录](progress/stage-macos-path-hierarchy.md)。

macOS CDC 路径详情分别显示路径判定和时钟对依据，列出已应用的时序例外，并为待确认的端点例外提供约束源码入口。详见 [路径时序依据阶段记录](progress/stage-macos-path-timing-evidence.md)。

macOS 的 Output Ports 分别呈现已报告的跨域和缺少源时钟的连接，后者可以直接打开对应的覆盖明细。详见 [输出覆盖审查阶段记录](progress/stage-macos-output-coverage-review.md)。

macOS 路径与规则窗格的已确认例外筛选纳入联合覆盖，并可直接筛选待确认的端点例外。详见 [联合时序覆盖阶段记录](progress/stage-macos-combined-timing-coverage.md)。

时钟对汇总按路径关系分别统计。macOS 报告中的路径数可直接打开对应路径组。详见 [时钟对审查阶段记录](progress/stage-macos-clock-pair-review.md)。

macOS 源码窗格支持在已访问位置间前进和后退。打开失效的源码链接时保留当前阅读位置。详见 [源码导航历史阶段记录](progress/stage-macos-source-navigation-history.md)。

macOS 重跑和取消分析时会显示上一次结果的时间及来源，取消后等待工作线程停止。详见 [分析结果来源阶段记录](progress/stage-macos-analysis-result-provenance.md)。

macOS 分析运行期间仍可浏览已保留的结果。报告和示意图导出、豁免修改在工作线程停止后恢复。详见 [只读审查阶段记录](progress/stage-macos-read-only-review.md)。

macOS 的 Run 会采用原生工程嵌套 `.f` 清单的新展开结果，包含 RTL 源文件、宏、包含目录及诊断。清单改向后仍保护读过的清单文件。详见 [嵌套清单刷新阶段记录](progress/stage-macos-nested-file-list-refresh.md)。

macOS 重跑导入的厂商工程时会重新读取原入口，跟随 Quartus 当前修订，并保留显式选择的 Gowin 网表。详见 [厂商工程刷新阶段记录](progress/stage-macos-vendor-project-refresh.md)。

macOS 在后台重读工程清单和厂商配置。重读期间可浏览保留的结果，也可取消重跑或发出关闭请求。详见 [后台重读阶段记录](progress/stage-macos-background-project-reload.md)。

macOS 通过菜单、最近工程、拖放或启动参数打开工程时也使用后台加载。加载失败或在切换前取消会保留当前工程及结果。详见 [后台打开阶段记录](progress/stage-macos-background-project-open.md)。

macOS 时钟关系矩阵按需读取单元格。大型工程保留全部行列、方向和关系说明，同时减少矩阵就绪时间和内存。详见 [时钟关系矩阵阶段记录](progress/stage-macos-lazy-clock-relations.md)。

macOS Messages 直接引用分析诊断，按需格式化可显示的行。Strict CDC 筛选、全部诊断的顺序和源码跳转均可保留。详见 [诊断面板阶段记录](progress/stage-macos-lazy-diagnostics.md)。

macOS Output Ports 按需读取输出跨域记录。豁免筛选后，详情、约束跳转和豁免操作仍指向原跨域。详见 [输出跨域表格阶段记录](progress/stage-macos-lazy-output-ports.md)。

macOS Waivers 按需读取豁免记录。状态筛选保留可见的选择，源码跳转、编辑和删除均使用该记录。详见 [豁免表格阶段记录](progress/stage-macos-lazy-waivers.md)。

macOS 桌面报告按每页 100 组显示时钟对汇总。每页可跳转到对应跨域，HTML 导出包含完整汇总。详见 [时钟对报告分页阶段记录](progress/stage-macos-clock-pair-report-pages.md)。

macOS 的文件菜单在后台导出 HTML、CSV 和建议 SDC，导出期间可继续审查当前结果。关闭窗口会等待写入完成，导出失败会在 Messages 显示原因。详见 [后台报告导出阶段记录](progress/stage-macos-background-report-exports.md)。

macOS 的 Clock Domains 按需展示各时钟和常量时钟的寄存器，超过 500 条时可分批继续查看并跳转源码。详见 [时钟寄存器审查阶段记录](progress/stage-macos-clock-register-review.md)。

macOS 桌面报告可分批审查全部组合环路切断记录，每个端点都保留可用的源码链接。翻页保留当前时钟对页。详见 [组合环路报告分页阶段记录](progress/stage-macos-loop-cut-report-pages.md)。

macOS 源码导航会核对已显示文件的磁盘版本。历史遇到已修改内容时清除旧行高亮，遇到已删除文件时报告错误并跳过。详见 [源码文件版本阶段记录](progress/stage-macos-source-file-revisions.md)。

macOS 桌面报告按每页最多 100 条显示未建模或近似处理的 RTL 记录，保留 Strict CDC 入口、源码跳转和完整 HTML 导出。详见 [未建模 RTL 报告分页阶段记录](progress/stage-macos-unsupported-rtl-report-pages.md)。

macOS 的 Max-delay limits 表格按需读取最大延时记录，保留完整范围、Tcl 值来源及到约束行的跳转。详见 [最大延时列表阶段记录](progress/stage-macos-lazy-max-delay-limits.md)。

macOS 可临时查看筛选之外的跨域路径，并返回原筛选和选中项。违规及关联路径跳转保持源码和示意图对应。详见 [路径审查筛选恢复阶段记录](progress/stage-macos-path-filter-return.md)。

macOS 同一已加载工程重跑后，按时钟名称、实例层次名和有向时钟对恢复 CDC Paths 筛选。路径用唯一且已验证的指纹重选。详见 [重跑后路径审查阶段记录](progress/stage-macos-path-review-rerun.md)。

macOS 重跑后按时钟名称恢复 Rule Violations 筛选，并用唯一且已验证的跨域指纹和规则编号恢复选中项。失去唯一匹配时清除选择，等待用户选择新的豁免目标。详见 [重跑后规则违规审查阶段记录](progress/stage-macos-rule-review-rerun.md)。

macOS 重跑后，Output Ports 使用唯一且已验证的指纹恢复仍在当前筛选内的输出跨域。无唯一可见匹配时等待用户选择新的豁免目标。详见 [重跑后输出跨域审查阶段记录](progress/stage-macos-output-review-rerun.md)。

macOS 重跑后，Waivers 按 ID、实际文件和完整定义恢复仍符合状态筛选的豁免。外部修改或删除原定义后，编辑和删除等待用户重新选择。详见 [重跑后豁免审查阶段记录](progress/stage-macos-waiver-review-rerun.md)。

macOS 的 File 菜单支持后台导出 JSON 报告，采用 CLI 的结果格式并包含 Strict CDC 判定与全部组合环路切断记录。详见 [桌面 JSON 导出阶段记录](progress/stage-macos-json-report-export.md)。

macOS 示意图 PNG 按完整场景等比输出。超大图像限制栅格边长和像素数，空的或无效的栅格会保留既有文件。详见 [示意图 PNG 尺寸阶段记录](progress/stage-macos-schematic-png-bounds.md)。

macOS 在后台编码和写入示意图 PNG，并在后台生成和写入 SVG。切换路径期间仍会保存导出时选中的图，关闭窗口会等待导出完成。详见 [示意图后台导出阶段记录](progress/stage-macos-background-schematic-export.md)。

macOS 报告每页显示最多 100 个同步器结构。点击路径数量可审查该结构的所有成员路径，并返回原筛选和选中项。详见 [同步器结构审查阶段记录](progress/stage-macos-synchronizer-review.md)。

批量 SVG 导出和 HTML 内嵌示意图共用同一份时钟颜色表。本地 macOS 构建逐文件核对了输出与上一阶段一致。详见 [批量 SVG 导出阶段记录](progress/stage-macos-svg-batch.md)。

层次树与 CDC 路径间的跳转复用按完整实例名建立的索引。详见 [层次导航索引阶段记录](progress/stage-macos-hierarchy-lookup.md)。

macOS 路径详情最多内嵌 8 个同步器成员链接，大型组可从详情直接打开完整成员表。详见 [同步器成员预览阶段记录](progress/stage-macos-structure-path-preview.md)。

CDC 路径和违规表复用已转换的筛选值。ASCII 名称搜索可直接匹配，Unicode 名称继续按 Qt 规则匹配。详见 [macOS 审查筛选性能阶段记录](progress/stage-macos-review-filters.md)。

示意图按原有顺序选取路径，在发现第一条超出上限的不同路径后停止收集候选。详见 [macOS 示意图路径上限阶段记录](progress/stage-macos-schematic-budget.md)。

示意图只在需要补查源码位置时建立节点名称索引。空结果可以直接显示，已有位置的图可以直接开始绘制。详见 [macOS 示意图名称索引阶段记录](progress/stage-macos-schematic-index.md)。

示意图针对路径较少的大工程，只缓存路径可能用来回查源码位置的节点名。详见 [macOS 示意图源码位置索引阶段记录](progress/stage-macos-schematic-location.md)。

macOS 报告中的规则命中数可打开该规则的所有命中，并可返回原筛选和选中项。详见 [规则汇总审查阶段记录](progress/stage-macos-rule-report-review.md)。

macOS 从 Strict CDC 报告审查输出跨域时使用验收条件临时筛选，返回后恢复原豁免筛选和选中项。详见 [输出阻断项审查阶段记录](progress/stage-macos-output-blocker-review.md)。

macOS Messages 可按诊断代码、内容、备注、源文件路径和严重级别筛选。Strict CDC 的诊断链接保留独立的审查范围，返回后恢复人工筛选。详见 [诊断搜索阶段记录](progress/stage-macos-message-search.md)。

Strict CDC 策略 153 在 macOS 上解析 Vivado `get_nets -regexp` 的实际网络名和总线位。专项测试复用了 ADI 原始层次表达式。该工程声明的 `-through` 路径例外仍保留为阻断项。详见 [Vivado 网络正则阶段记录](progress/stage-macos-xdc-net-regexp.md)。

Strict CDC 策略 154 在 macOS 上识别 Vivado `set_false_path -through` 的网络和层次引脚集合，按顺序核对每条分支。ADI 原始声明在专项 RTL 中只覆盖经过所选网络的依赖。详见 [Vivado 路径经过点阶段记录](progress/stage-macos-xdc-through.md)。

Strict CDC 策略 155 在 macOS 上按寄存器、位和引脚角色匹配 Vivado `-through` 指定的叶引脚。Digilent 原始 XDC 现可为两条握手跨域提供具体约束依据。详见 [Vivado 寄存器经过引脚阶段记录](progress/stage-macos-xdc-register-waypoints.md)。

Strict CDC 策略 156 在 macOS 上使用 Tcl 正则解析 Vivado `get_pins -regexp`，并保留匹配引脚的物理对象。Digilent 原始同步器 XDC 的复位选择已验证，另一条综合生成层次名仍报告未命中。详见 [Vivado 引脚正则阶段记录](progress/stage-macos-xdc-pin-regexp.md)。

Strict CDC 策略 157 在 macOS 上为 VHDL 生成块中驱动外层信号的寄存器保留综合名称别名。Digilent 原始同步器 XDC 的 `ReRegister.iIn_q` 现可绑定到实际寄存器及复位引脚。详见 [VHDL 生成块引脚阶段记录](progress/stage-macos-vhdl-generate-pin-names.md)。

Strict CDC 策略 158 在 macOS 上支持 Vivado `get_nets -filter` 按全层次名称筛选物理网络。Xilinx MIG 原始约束可定位 `sys_rst_i`，例外仅覆盖经过该网络的跨域。详见 [Vivado 网络名称筛选阶段记录](progress/stage-macos-xdc-net-name-filters.md)。

Strict CDC 策略 159 在 macOS 上支持 Vivado `get_nets -filter` 读取带显式保留声明的 HDL 网络属性。Microwatt 原始 LiteEth 约束可识别 `MR_FF` 标记的首级同步器网络。详见 [Vivado 网络属性筛选阶段记录](progress/stage-macos-xdc-net-attributes.md)。

Strict CDC 策略 160 在 macOS 上读取 Vivado XDC 中含时钟偏斜的最大延时，报告数值、作用范围及源码位置，继续按原有时钟证据审查跨域。Microwatt 原始 LiteEth XDC 的 2 ns 限值已纳入验证。详见 [含时钟偏斜的最大延时阶段记录](progress/stage-macos-xdc-clock-inclusive-delay.md)。

Strict CDC 策略 161 在 macOS 上报告 Vivado XDC 的最小延时，保留有符号的限值、起止对象和源位置。ADI 原始约束的 1 ns 最小延时和 5 ns 最大延时分别显示。Fuxi 的综合引脚仍待核对。详见 [Vivado 最小延时阶段记录](progress/stage-macos-xdc-min-delay.md)。

Strict CDC 策略 162 在 macOS 上识别 AXI Quad SPI v3.2 的 7 系列配置时钟查找名称。Fuxi 的 1.500 ns 最大延时和 0.100 ns 最小延时进入报告，原有跨域继续按实际寄存器连接检查。详见 [配置时钟延时阶段记录](progress/stage-macos-xdc-startup-delay.md)。

Strict CDC 策略 163 在 macOS 上显示 Vivado XDC 多周期声明及实际选中的时钟，保留 setup、hold、参考时钟、沿选择和源码位置。Fuxi 原始工程的四条闪存约束纳入验证。详见 [多周期路径阶段记录](progress/stage-macos-xdc-multicycle.md)。

Strict CDC 策略 164 在 macOS 上为 Vivado 查询识别 Verilog 转义标识符。OV13850 在显式分析原始 MIG 生成网表时，两条 ISERDES 多周期声明可匹配实际层次实例。详见 [Vivado 转义名称阶段记录](progress/stage-macos-xdc-escaped-names.md)。

Strict CDC 策略 165 在 macOS 上识别生成网表中的 `PHASER_IN_PHY` 和 `PHASER_OUT_PHY` 接口。OV13850 的 MIG XDC 可定位 `DQSFOUND` 和 `OSERDESRST`。PHY 校准、内部依赖与输出时序继续进入严格验收。详见 [PHASER 接口阶段记录](progress/stage-macos-xilinx-phaser.md)。

Strict CDC 策略 166 在 macOS 上识别 MIG 网表中的 `PHY_CONTROL/RESET` 引脚。OV13850 原始 XDC 的 5 ns 最大延时可在报告中查看，控制器内部时序和校准仍需验证。详见 [PHY 复位延时阶段记录](progress/stage-macos-mig-phy-control.md)。

Strict CDC 策略 167 按 `CLKDIVP` 分析 MIG `MEMORY_DDR3` 模式下的 `ISERDESE2` 并行寄存器，保留 PHASER 时序待核验状态。详见 [DDR3 反串行器时钟阶段记录](progress/stage-macos-mig-iserdes-clock.md)。

Strict CDC 策略 168 在 macOS 上识别 MIG 单端 DQ 缓冲与细延时单元之间的读数据连线，保留板级端接和 PHY 校准核验。详见 [DDR3 DQ 读数据阶段记录](progress/stage-macos-mig-dq-read-path.md)。

Strict CDC 策略 169 在 macOS 上追踪 MIG 差分 DQS 缓冲的板级接收与本地写回环，保留 PHY 相位和端接核验。详见 [DDR3 DQS 回环阶段记录](progress/stage-macos-mig-dqs-feedback.md)。

Strict CDC 策略 170 在 macOS 上识别 MIG `IN_FIFO` 和 `OUT_FIFO` 的实际读写域与有效数据位，保留内部跨域协议及复位释放核验。详见 [DDR3 I/O FIFO 时钟域阶段记录](progress/stage-macos-mig-io-fifo-domains.md)。

Strict CDC 策略 171 在 macOS 上识别 `PHASER_REF` 的参考、复位、掉电和锁定引脚，复位报告可定位实际 `LOCKED` 源并保留锁定时序核验。详见 [DDR3 参考 DLL 阶段记录](progress/stage-macos-mig-phaser-ref.md)。

Strict CDC 策略 172 在 macOS 上识别 7 系列 `ODDR` 的复位与置位下拉，继续检查实际控制驱动和普通悬空依赖。详见 [DDR3 ODDR 控制下拉阶段记录](progress/stage-macos-mig-oddr-pulldown.md)。

Strict CDC 策略 173 在 macOS 上按 Vivado 原生 Block Memory Generator 的写端口与数据位宽建模。OV13850 的两处帧缓冲通过原始 XCI 的 64↔256 位分段仿真。详见 [异宽块内存阶段记录](progress/stage-macos-xci-block-memory-width.md)。

Strict CDC 策略 174 在 macOS 上解析跨模块的固定读地址，按实际读取的存储位生成路径证据和指纹，并单列固定元素越界。详见 [固定地址内存读取阶段记录](progress/stage-macos-fixed-memory-read.md)。

Strict CDC 策略 175 在 macOS 上将固定读值传入后续门控和时钟追踪。嵌套索引使用共享常量证明，未知地址与有源分支继续参与分析。详见 [固定读取后的门控与时钟阶段记录](progress/stage-macos-indexed-read-constant.md)。

Strict CDC 策略 176 在 macOS 上精确追踪部分越界的 Verilog packed 读取，并按 VHDL 切片的完整边界规则报告无效读取。详见 [部分越界读取阶段记录](progress/stage-macos-partial-indexed-read.md)。

Strict CDC 策略 177 在 macOS 上从 ALTPLL 配置和已知输入波形推导输出相移和占空比，并供后续生成时钟的边沿约束使用。详见 [ALTPLL 生成时钟波形阶段记录](progress/stage-macos-altpll-waveform.md)。

Strict CDC 策略 178 保留缺少可验证参考源的分频时钟及其跨域路径，将标称周期与依赖它的边沿推导和 Tcl 最大延迟分开核验。详见 [分频参考源阶段记录](progress/stage-macos-unverified-divider-master.md)。

Strict CDC 策略 179 使用 VHDL 整数的原始子类型范围核验预定义比较。达到阈值或缺少可验证上电状态的信号保留依赖。详见 [VHDL 整数比较阶段记录](progress/stage-macos-vhdl-integer-bounds.md)。

Strict CDC 策略 180 按每个 Verilog 写入过程实际覆盖的存储位追踪读依赖。MiSTVGA 的 FIFO 和 VGA 行数据保留真实跨域，写入重叠与无写入的位分别核验。详见 [多写入存储器阶段记录](progress/stage-macos-memory-write-coverage.md)。

Strict CDC 策略 181 识别静态 Verilog `$readmemh` 和 `$readmemb` 初始化。已读取的只读数据进入 CDC 依赖分析，写入域、稀疏地址和异常文件继续核验。详见 [Verilog 存储器文件初始化阶段记录](progress/stage-macos-verilog-memory-file-init.md)。

Strict CDC 策略 182 识别只有初值的 Verilog 存储位。未初始化位、冲突初值和无法验证的写入继续进入严格验收，实际运行时写入保留时钟域。详见 [Verilog 只初始化存储位阶段记录](progress/stage-macos-verilog-initial-storage.md)。

macOS 语料回归修复了大报告匹配停滞和 PULP AXI 夹具未接线，更新了固定工程的本机断言。SURF 的 XAUI 与 CAUI-4 保留了带静态初值的 VHDL 信号和部分写入需要处理的原始输入。详见 [真实工程回归记录](progress/stage-macos-corpus-verification.md)。

Strict CDC 策略 183 将有明确二值初值且无运行时驱动的 VHDL 信号位表示为常量。断言覆盖部分记录写入、子实例输出、定时写入和未初始化位。详见 [VHDL 静态信号初值记录](progress/stage-macos-vhdl-initial-storage.md)。

Strict CDC 策略 184 对原生 Verilog 和 SystemVerilog 输出端口建模位宽扩展。Corundum 的无符号补位和有符号跨域反例均纳入验证。详见 [Verilog 输出端口扩宽记录](progress/stage-macos-verilog-output-width.md)。

Strict CDC 策略 185 对无法建模的 VHDL 等待语句报告源位置并阻断验收，防止遗漏定时驱动或错误推导寄存器。详见 [VHDL 等待语句阶段记录](progress/stage-macos-vhdl-wait-coverage.md)。

Strict CDC 策略 186 对 Verilog 实例化 VHDL 时的扩宽输出保留补零或符号位驱动。双向端口必须与连接目标等宽。详见 [混合语言输出位宽阶段记录](progress/stage-macos-mixed-output-width.md)。

Strict CDC 策略 187 使用 VHDL 实例泛型解析后的输入端口宽度绑定 SystemVerilog 表达式，保留符号位、算术进位和填充字面量的实际值。详见 [混合语言输入位宽阶段记录](progress/stage-macos-mixed-input-width.md)。

Strict CDC 策略 188 使用已解析的 VHDL 输入位宽绑定 SystemVerilog 数组赋值模式。无效的显式输入在连接位置报告错误。详见 [混合语言输入赋值模式阶段记录](progress/stage-macos-mixed-input-pattern.md)。

Strict CDC 策略 189 对 VHDL 实例化的 Verilog 输出应用补零、符号扩展和截断规则，双向连接要求等宽。详见 [VHDL 父模块输出扩宽阶段记录](progress/stage-macos-mixed-reverse-output-width.md)。

Strict CDC 策略 190 按声明的索引绑定 VHDL 对 Verilog 端口和打包字段的部分关联，保留嵌套切片范围并拦截无效选择。详见 [混合语言形式端口索引阶段记录](progress/stage-macos-mixed-formal-ranges.md)。

Strict CDC 策略 191 在 Verilog 端口的 VHDL 部分关联中解析静态范围属性和整数子类型，并按零位宽处理合法空切片。详见 [混合语言静态范围阶段记录](progress/stage-macos-mixed-static-ranges.md)。

Strict CDC 策略 192 保留 Verilog 端口的固定数组维度和打包字段布局。VHDL 对外层索引的关联按完整元素接线，继续保留嵌套索引和字段路径。详见 [混合语言数组端口阶段记录](progress/stage-macos-mixed-array-shapes.md)。

Strict CDC 策略 193 回移植 slang 的打包数组类型修复。原生 Verilog 和 SystemVerilog 按声明索引追踪打包元素，混合端口接线使用相同元素类型与符号性。详见 [打包数组位选阶段记录](progress/stage-macos-packed-selection.md)。

macOS 离线构建按依赖源码目录应用补丁。固定提交的 Git 检出和解包在其他 Git 工作树中的源码归档使用同一套补丁检查。详见 [离线补丁加载阶段记录](progress/stage-macos-offline-patch-loader.md)。

Strict CDC 策略 194 在 VHDL 实例化 Verilog 时保留输入端口默认值，并优先应用适用的 VHDL 组件声明默认值。参数特化、组件泛型、显式 `open`、部分关联和四态默认值均已纳入回归。详见 [混合语言 Verilog 输入默认值阶段记录](progress/stage-macos-mixed-sv-input-defaults.md)。

Strict CDC 策略 195 按 VHDL 组件声明顺序解析位置端口关联，再按端口名称绑定到 Verilog。Microwatt UART 的等价具名与位置接线用于核对完整路径。详见 [VHDL 组件端口顺序阶段记录](progress/stage-macos-mixed-component-port-order.md)。

Strict CDC 策略 196 修复 VHDL 泛型传递到 Verilog 时的位置错绑和默认值丢失。组件泛型先按 VHDL 声明求值，再按同名参数传入 Verilog。详见 [混合语言泛型关联阶段记录](progress/stage-macos-mixed-generic-map.md)。

Strict CDC 策略 197 按 VHDL 组件声明解析部分端口映射，保留升序、移位索引和字段的实际位序。详见 [混合语言组件局部接线阶段记录](progress/stage-macos-mixed-component-formal-shape.md)。

Strict CDC 策略 198 使用组件声明的类型和索引解析混合语言输入聚合，求值后再应用 Verilog 位宽转换。直接实例化的一维聚合使用外部端口的声明索引。详见 [混合语言输入聚合阶段记录](progress/stage-macos-mixed-input-aggregate-context.md)。

Strict CDC 策略 199 拒绝 VHDL 聚合的重复或重叠关联，以及错误的 `others` 和位置顺序。合法单空范围保留零长度、边界和方向。详见 [VHDL 聚合选择校验阶段记录](progress/stage-macos-vhdl-aggregate-choice-validation.md)。

Strict CDC 策略 200 保留多维 VHDL 聚合的所有已解析范围和位序，并拒绝形状不一致的子聚合与数组转换。详见 [多维 VHDL 聚合阶段记录](progress/stage-macos-vhdl-multidimensional-aggregate.md)。

Strict CDC 策略 201 按固定下标筛选 VHDL 多维数组运行时读取的候选元素，再按各维度范围保留动态选择和 CDC 依赖。详见 [多维 VHDL 动态读取阶段记录](progress/stage-macos-vhdl-multidimensional-dynamic-read.md)。

Strict CDC 策略 202 建模多维和嵌套 VHDL 数组的运行时元素写入，按实际候选位保留 CDC 依赖，并独立校验各维度的写入地址。详见 [多维 VHDL 动态写入阶段记录](progress/stage-macos-vhdl-multidimensional-dynamic-write.md)。

Strict CDC 策略 203 按位追踪动态写入的数据依赖，保留重叠切片的所有实际来源，并按实例连线已证明的地址追踪固定写入。详见 [动态写入位依赖阶段记录](progress/stage-macos-indexed-write-bit-dependencies.md)。

Strict CDC 策略 204 对动态读取追踪实际可达的数据位，保留数据、选择器与固定越界地址的判定。详见 [动态读取位依赖阶段记录](progress/stage-macos-indexed-read-bit-dependencies.md)。

Strict CDC 策略 205 根据已证明的二进制下标位缩小动态读写的候选地址，保留可达数据和运行时地址的跨域依赖。详见 [部分已知下标阶段记录](progress/stage-macos-indexed-selector-known-bits.md)。

Strict CDC 策略 206 将动态写入无法覆盖的位视作原值直通，恢复时钟域和固定控制信号的追踪。详见 [动态写入直通阶段记录](progress/stage-macos-indexed-write-pass-through.md)。

Strict CDC 策略 207 复用已知下标位证明，恢复动态读取中同源同极性的时钟及生成时钟追踪。详见 [动态读取同源时钟阶段记录](progress/stage-macos-indexed-read-clock-equivalence.md)。

Strict CDC 策略 208 在动态下标切换时建立物理采样域，保留可达跨域以及分支时序和越界诊断。详见 [动态时钟切换阶段记录](progress/stage-macos-indexed-clock-switching.md)。

Strict CDC 策略 209 递归核验查表产生的时钟选择地址，保留有效的查表位和已证明的常量。详见 [查表时钟追踪阶段记录](progress/stage-macos-indexed-clock-lookup.md)。

Strict CDC 策略 210 在时钟声明处区分下标的物理驱动与数据端的时序身份。详见 [受约束地址驱动阶段记录](progress/stage-macos-indexed-clock-boundary.md)。

Strict CDC 策略 211 在读写中保留下标的同源、反相和符号扩展关系，筛除硬件上不可达的地址。详见 [相关下标位阶段记录](progress/stage-macos-indexed-correlated-address.md)。

Strict CDC 策略 212 检查动态写入结果中可达的替换值和保留值，恢复由这类查表地址确定的捕获时钟。详见 [动态写入地址阶段记录](progress/stage-macos-indexed-write-address.md)。

Strict CDC 策略 213 直接追踪动态写入产生的捕获时钟。同源分支保留时钟和极性，选择改变时保留跨域路径及切换风险。详见 [动态写入时钟阶段记录](progress/stage-macos-indexed-write-clock.md)。

Strict CDC 策略 214 将必定覆盖的动态写入位从旧值依赖中移除，保留实际可达的替换数据和地址跨域。详见 [动态写入旧值阶段记录](progress/stage-macos-indexed-write-retention.md)。

Strict CDC 策略 215 保留 packed 部分越界写入实际覆盖的位，并在计算切片偏移时避免窄地址回绕。详见 [切片写入边界阶段记录](progress/stage-macos-indexed-write-edge.md)。

Strict CDC 策略 216 按 Verilog 语义跳过已证实含 X/Z 的写入下标，并在地址分析前应用二态转换。详见 [非二值写入下标阶段记录](progress/stage-macos-indexed-write-nonbinary.md)。

Strict CDC 策略 217 按二态读取语义补零，并同时追踪能够到达捕获端的时钟及地址分支。详见 [二态读取边界阶段记录](progress/stage-macos-indexed-read-two-state.md)。

Strict CDC 策略 218 按位追踪 SystemVerilog 打包结果中的二态转换。越界读取经拼接、命名连线或子模块端口转换为零时，后续时钟分析可恢复实际捕获域。详见 [打包二态转换阶段记录](progress/stage-macos-indexed-read-packed-cast.md)。

Strict CDC 策略 219 保留四态 Verilog 无效读取产生的确定 X。精确比较可以据此追踪实际捕获时钟，动态分支及直接使用无效读取的覆盖问题仍可见。详见 [四态读取阶段记录](progress/stage-macos-four-state-indexed-read.md)。

Strict CDC 策略 220 识别由运行时精确比较产生的二值下标，恢复下一级查表中的实际捕获时钟，并继续报告未驱动输入和未核验切换。详见 [精确比较下标阶段记录](progress/stage-macos-exact-indexed-clock-address.md)。

Strict CDC 策略 221 识别固定操作数门电路、单比特比较和二态转换中的同源下标位，按实际可达地址追踪时钟、读取数据和写入位置。详见 [派生下标阶段记录](progress/stage-macos-derived-indexed-address.md)。

Strict CDC 策略 222 使用宽位下标的高位约束核对实际读写候选，保留符号扩展、越界分支和运行时地址的跨域依赖。详见 [宽位下标阶段记录](progress/stage-macos-wide-indexed-address.md)。

Strict CDC 策略 223 保留四态运行时下标的有效地址和 X/Z 分支。下一级读取按类型填充，写入保留原值，真实时钟和跨域继续参与分析。详见 [四态地址分支阶段记录](progress/stage-macos-driven-four-state-address.md)。

macOS 大型 CSV 导出按行分块写入。本地重新测量 100k 与百万寄存器的分析、报告导出及峰值内存，并核对报告内容。详见 [CSV 导出阶段记录](progress/stage-macos-streamed-csv-reports.md) 和 [规模基准](benchmarks.md)。

macOS JSON 导出逐节点写出实例树、逐条写出同步器结构，并合并输出缓冲。阶段验证覆盖原有字段、嵌套格式、大工程内存和包内导出。详见 [JSON 导出阶段记录](progress/stage-macos-streamed-json-evidence.md)。

macOS 的 CDC 路径表复用当前排序列的时钟和端点名称。在百万寄存器工程上分别核对排序耗时、完整行顺序和路径选中项。详见 [路径表排序阶段记录](progress/stage-macos-path-table-sorting.md)。

macOS 从 CDC 方向图打开路径时复用该方向的分组。路径表将所选路径直接交给模型，并保留总数、排序与返回原筛选的操作。详见 [按方向打开路径的性能记录](progress/stage-macos-focused-cdc-paths.md)。

JSON 导出逐条写出有向时钟关系和诊断。在本机 macOS 对照 200 和 800 时钟工程，核对报告完整性、耗时和峰值内存。详见 [多时钟 JSON 导出阶段记录](progress/stage-macos-clock-json-relations.md)。

macOS 的 CLI 和桌面将 HTML 报告分块写入暂存文件。对照保留完整关系矩阵、诊断和原有的路径显示规则，并验证磁盘写入失败时保留旧报告。详见 [HTML 导出阶段记录](progress/stage-macos-streamed-html.md)。

CLI 的 `--quiet` 按计数汇总时钟对和重复的未知关系信息。独立核对默认模式、双向关系、告警及 Strict CDC 退出码，并在本机比较 200 和 800 时钟工程的标准输出。详见 [多时钟安静模式阶段记录](progress/stage-macos-quiet-clock-summary.md)。

macOS 的 Messages 面板在缩小搜索时复用已匹配的诊断。两种工程规模的回归核对诊断顺序、选中项、退格后恢复和 Qt 文本匹配。详见 [诊断增量筛选阶段记录](progress/stage-macos-message-refinement.md)。

建议 SDC 使用紧凑的时钟族关系表。在 macOS 核对大规模生成、回读后的关系、分组顺序和已有时序例外。详见 [紧凑时钟分组建议阶段记录](progress/stage-macos-compact-sdc-groups.md)。

时钟模型为同一时钟对共享默认判定依据，单向例外保留自己的依据。使用多时钟规模用例和本地固定 HDL 语料对照 CLI、报告和桌面矩阵。详见 [共享时钟依据阶段记录](progress/stage-macos-shared-clock-evidence.md)。

分析会话让各阶段共用结果缓冲，取消时回滚未完成阶段的诊断。已对照多时钟工程的峰值内存、完整报告和严格验收结果。详见 [分析诊断收集阶段记录](progress/stage-macos-in-place-diagnostics.md)。

规则与输出跨域豁免按指纹查找候选，并保留文件中的首条命中顺序。用 1,000 和 16,000 条指纹豁免核对分析时间、实际命中和 Strict CDC 结论。详见 [指纹豁免阶段记录](progress/stage-macos-indexed-waivers.md)。

Strict CDC 策略 224 将 Tcl 未定义变量读取报告为错误，阻止缺失值触发时钟互斥或覆盖有效的输入延迟。详见 [Tcl 变量读取阶段记录](progress/stage-macos-tcl-variable-reads.md)。

Strict CDC 策略 225 校验 Tcl `source` 的参数并使用声明的编码读取约束，保留由正确脚本分支得出的建域关系。详见 [Tcl 约束载入阶段记录](progress/stage-macos-tcl-source-loading.md)。

Strict CDC 策略 226 支持通过活动脚本路径和 Tcl 的只读路径查询载入关联约束。定向复测包括原始 Digilent 脚本和 MiSTVGA 的辅助文件路径。详见 [Tcl 脚本路径阶段记录](progress/stage-macos-tcl-script-paths.md)。

Strict CDC 策略 227 支持 Tcl 标量存在性、根变量链接及删除。MiSTVGA 的原始缓存条件现能定位缺失的初始化过程。详见 [Tcl 变量存在性阶段记录](progress/stage-macos-tcl-variable-existence.md)。

Strict CDC 策略 228 让未解析的 Tcl 命令替换保持待核验，阻止其被当作循环列表或条件结果。详见 [Tcl 未解析命令阶段记录](progress/stage-macos-tcl-unresolved-commands.md)。

Strict CDC 策略 229 按 Tcl 的引号、花括号、注释和嵌套脚本识别命令替换，避免把字符串内的互斥声明当作约束执行。详见 [Tcl 命令替换边界阶段记录](progress/stage-macos-tcl-bracket-boundaries.md)。

Strict CDC 策略 230 在命令替换内传播 Tcl 错误，避免用空值、后续赋值或参数替换失败的过程体确定时钟互斥。详见 [Tcl 命令替换错误阶段记录](progress/stage-macos-tcl-substitution-errors.md)。

Strict CDC 策略 231 按完整索引解析 Tcl 变量，并阻止标量和同名数组元素的类型冲突。详见 [Tcl 索引变量阶段记录](progress/stage-macos-tcl-indexed-variables.md)。

Strict CDC 策略 232 支持本机 Tcl 已知数组的加载、查询和清理，用原始 MiSTVGA 引脚配置循环验证。详见 [Tcl 本地数组阶段记录](progress/stage-macos-tcl-local-arrays.md)。

Strict CDC 策略 233 使用 Tcl 字符串与列表规则计算具体文本，修正带引号的元素、参数错误和嵌套索引造成的误放行。详见 [Tcl 字符串与列表阶段记录](progress/stage-macos-tcl-text-lists.md)。

Strict CDC 策略 234 传播 Tcl 完成状态，按过程、载入脚本和循环边界处理返回与错误。详见 [Tcl 完成状态阶段记录](progress/stage-macos-tcl-completion.md)。

Strict CDC 策略 235 支持 Tcl `catch` 的已知返回状态、类型化结果和错误重抛，并保留未建模操作的核验状态。详见 [Tcl catch 阶段记录](progress/stage-macos-tcl-catch.md)。

Strict CDC 策略 236 按 Tcl 列表边界展开参数，保留字面内容和已知集合元素的类型。详见 [Tcl 参数展开阶段记录](progress/stage-macos-tcl-expansion.md)。

Strict CDC 策略 237 按 Tcl `switch` 选择并执行实际约束分支，恢复由接口配置决定的时钟，避免继续使用无法核验的分支状态。详见 [Tcl switch 阶段记录](progress/stage-macos-tcl-switch.md)。

Strict CDC 策略 238 校验普通单边沿寄存器输出的声明时钟周期。ADI CN0506 的双路 RMII 原始 RTL 与约束用于验证建域、周期下界和告警。详见 [寄存器时钟周期阶段记录](progress/stage-macos-register-clock-period.md)。

Strict CDC 策略 239 将已证实的寄存器时钟周期冲突纳入时序证据判断，保留受影响的跨域路径、输出跨域及脉冲审查。详见 [周期冲突传播阶段记录](progress/stage-macos-clock-period-trust.md)。

Strict CDC 策略 240 在寄存器采样周期尚未得到证实的情况下，保留待核验周期及跨域路径。分文件到达的采样时钟可在最终建域时解析延期数值限制。详见 [寄存器采样周期补齐阶段记录](progress/stage-macos-late-register-period.md)。

Strict CDC 策略 241 在全部约束读完后复核 Tcl 已使用的时钟周期。周期变化或失去核验依据时，重新求值并保留受影响的跨域路径。详见 [Tcl 周期重定义阶段记录](progress/stage-macos-clock-period-rebind.md)。

Strict CDC 策略 242 复核 Quartus Tcl 已使用的时钟波形和占空比。后置声明改变所读属性或使其失去核验依据时，重新求值受影响的约束。详见 [Tcl 波形与占空比阶段记录](progress/stage-macos-clock-shape-rebind.md)。

Strict CDC 策略 243 核验 Tcl 已读取的时钟类型、虚拟与派生属性及物理时钟筛选中的主时钟。后置声明使读数失效时，重新求值受影响的约束。详见 [Tcl 时钟类型重定义阶段记录](progress/stage-macos-clock-type-rebind.md)。

Strict CDC 策略 244 复核 Tcl 以文本形式读取的时钟名称。名称消失、指向另一组目标或由后置声明占用时，重新求值受影响的约束。详见 [Tcl 时钟名称重绑定阶段记录](progress/stage-macos-clock-name-rebind.md)。

Strict CDC 策略 245 在 Tcl 插值、表达式、数组索引和正则查询中解析并核验时钟名称，避免用选择器文本或已失效的对象生成约束。详见 [Tcl 时钟文本插值阶段记录](progress/stage-macos-clock-text-interpolation.md)。

Strict CDC 策略 246 在 `assume_sync` 下保留 Tcl 重读撤销的时钟分组范围，展示受影响且仍待核验的跨域路径。详见 [Tcl 重读分组范围阶段记录](progress/stage-macos-tcl-replay-group-scopes.md)。

Strict CDC 策略 247 在 `assume_sync` 下保留 Tcl 重读撤销的假路径及纯数据最大延迟的审查范围，并按边沿、时序检查和实际端点限定路径。详见 [Tcl 重读时序例外阶段记录](progress/stage-macos-tcl-replay-exception-scopes.md)。

Strict CDC 策略 248 在 Tcl 重读撤销有效 I/O 延迟后，按端口位和时序项报告最终未覆盖的边界。详见 [Tcl 重读 I/O 边界阶段记录](progress/stage-macos-tcl-replay-io-boundaries.md)。

Strict CDC 策略 249 分别核对同一端口位的各个有效延迟参考，保留仅失去一个时钟、参考边沿或参考引脚时的审查证据。详见 [Tcl 重读 I/O 延迟参考阶段记录](progress/stage-macos-tcl-replay-io-references.md)。

建议 SDC 在原有时钟分组被跳过后提示审查，并暂缓导出新异步分组。详见 [时钟分组建议导出阶段记录](progress/stage-macos-sdc-suggest-skipped-groups.md)。

建议 SDC 核对候选时钟名称对已有字面与通配分组选择器的影响，防止回读时意外改变互斥或异步分组。详见 [时钟分组成员回读阶段记录](progress/stage-macos-sdc-suggest-group-membership.md)。

建议 SDC 也核对 I/O 延迟参考和时序例外的命名选择器。新增同名时钟可能在原 `get_clocks` 查询的声明范围之外，导出会暂缓这类声明。详见 [时序参考回读阶段记录](progress/stage-macos-sdc-suggest-delay-references.md)。

收发器、黑盒和 RTL 分频器的时钟建议使用展开后的实例路径，并逐位核验目标。生成块中的点号按原名称保留。详见 [时钟建议目标回读阶段记录](progress/stage-macos-sdc-suggest-clock-targets.md)。

时钟建议保留分析器已验证的周期。Quartus 建议显式使用纳秒，回读时保留原有默认单位。详见 [时钟周期回读阶段记录](progress/stage-macos-sdc-suggest-clock-periods.md)。

分频边沿建议可使用已声明基础时钟的默认波形，保留已知分频器启动状态对应的相位。详见 [默认主时钟波形阶段记录](progress/stage-macos-sdc-suggest-default-waveforms.md)。

级联 RTL 分频器按依赖顺序输出建议，并在下游边沿计算中使用已导出的上游启动波形。无法导出上游声明时，其依赖项进入人工复核。详见 [级联分频建议阶段记录](progress/stage-macos-sdc-suggest-divider-chains.md)。

暂缓导出的输入或不透明输出时钟会阻止下游分频约束，包括经过厂商自动派生时钟的依赖。详见 [分频主时钟可用性阶段记录](progress/stage-macos-sdc-suggest-master-availability.md)。

输入时钟建议核对端口位唯一性，并使用 HDL 声明中的数组和向量下标。同名目标进入人工复核，涉及这些时钟的跨域关系保持可见。详见 [输入时钟端口回读阶段记录](progress/stage-macos-sdc-suggest-primary-targets.md)。

时钟建议核对已有生成时钟的 `-master_clock` 选择，保留原有绑定和未解析的跨域关系。详见 [生成时钟主引用回读阶段记录](progress/stage-macos-sdc-suggest-master-references.md)。

时钟建议保护延迟表达式引用的待确认周期，并核对已有最小或最大时延约束的时钟选择。详见 [延迟表达式周期回读阶段记录](progress/stage-macos-sdc-suggest-delay-limits.md)。

建议 SDC 核对保留的 `get_clocks -filter` 和 `-include_generated_clocks` 成员，并把会改变既有筛选或展开结果的声明转为复核提示。详见 [时钟筛选回读阶段记录](progress/stage-macos-sdc-suggest-clock-filters.md)。

建议 SDC 核对 Tcl 已读取的时钟属性及其主时钟依赖，避免占位周期和候选名称使现有约束失效。详见 [Tcl 已读时钟属性阶段记录](progress/stage-macos-sdc-suggest-tcl-readbacks.md)。

同步回绕计数器的重复波形若能用三个边沿表示，且已知上电值和主时钟波形，建议 SDC 会给出周期、占空比和启动相位。详见 [同步回绕计数器阶段记录](progress/stage-macos-sdc-suggest-counter-wrap.md)。

建议 SDC 支持固定终值后同步加载常量的递增和递减计数器。初值必须在重复计数范围内，且所选位须具有稳定的单脉冲波形。详见 [同步重载计数器阶段记录](progress/stage-macos-sdc-suggest-counter-reload.md)。

Strict CDC 策略 250 将失败的 `get_clocks` 查询传递给消费它的约束或 Tcl 条件，避免把查询失败当成已验证的空集合。详见 [失败的时钟查询阶段记录](progress/stage-macos-invalid-clock-queries.md)。

Strict CDC 策略 251 将失败的端口、引脚、网络和单元查询同样保留为待核验，避免把失败或部分结果用于时钟查询、分组和路径例外。详见 [失败的对象查询阶段记录](progress/stage-macos-invalid-object-queries.md)。

Strict CDC 策略 252 保留混合 Tcl 列表的已知成员与顺序，并核对只接受设计对象的约束和查询所用的完整集合。详见 [混合 Tcl 对象与文字阶段记录](progress/stage-macos-object-collection-members.md)。

Strict CDC 策略 253 区分 nextpnr 预打包脚本中独立的顶层时钟声明、字符串内容和执行条件未确认的调用，并保留原始行号。详见 [nextpnr 时钟声明作用域阶段记录](progress/stage-macos-nextpnr-script-scope.md)。

Strict CDC 策略 254 按 Yosys 字面网络名解析 nextpnr 时钟，验证位下标与唯一物理来源，并把歧义和未匹配目标列为待核验。详见 [nextpnr 字面网络目标阶段记录](progress/stage-macos-nextpnr-literal-nets.md)。

Strict CDC 策略 255 核对 Lattice LPF 时钟和路径例外的语句边界，并支持紧邻数值的时间单位及 Diamond 单元名末尾的斜杠。详见 [LPF 语句边界阶段记录](progress/stage-macos-lpf-statement-boundaries.md)。

Strict CDC 策略 256 在 macOS 上按 LPF 指定的网络或器件引脚应用路径例外，并拒绝混用时钟和非时钟端点的定向声明。详见 [LPF 网络和引脚例外阶段记录](progress/stage-macos-lpf-block-waypoints.md)。

Strict CDC 策略 257 在 macOS 上读取 LPF 命名总线。只有每个成员均已解析时，`BLOCK BUS` 才对经过成员的路径生效。详见 [LPF 总线路径例外阶段记录](progress/stage-macos-lpf-bus-exceptions.md)。

Strict CDC 策略 258 在导入 Diamond 工程时核对默认实现的活动 LPF。多个不同文件同时启用时会列出候选并停止导入，重复引用同一路径只读取一次。详见 [Diamond 活动 LPF 阶段记录](progress/stage-macos-diamond-active-lpf.md)。

Strict CDC 策略 259 导入 Diamond 的活动 LDC，并在 LPF 前读取其时序约束。两份文件中的等效主时钟共用同一标识，保留综合约束中的方向性证据。详见 [Diamond LDC 阶段记录](progress/stage-macos-diamond-ldc.md)。

Strict CDC 策略 260 支持 MachXO2 的 ODDRXE。分析保留两路 DDR 数据的采样边沿，并核验相反的固定数据相位是否可转发输入时钟。详见 [MachXO2 ODDRXE 阶段记录](progress/stage-macos-machxo2-oddrxe.md)。

Strict CDC 策略 261 检查物理输入时钟被当作数据采样的路径，覆盖输入时钟的上升和下降沿。详见 [时钟输入采样阶段记录](progress/stage-macos-sampled-clock-inputs.md)。

Strict CDC 策略 262 读取 Diamond LPF 中带明确参考时钟的 `INPUT_SETUP` 和 `CLOCK_TO_OUT`，保留建立和保持检查及原始行号。详见 [LPF I/O 时序阶段记录](progress/stage-macos-lpf-io-timing.md)。

Strict CDC 策略 263 支持 Colorlight ECP5 的 `IB`、`DELAYG` 与 `PDPW16KD`，保留缓冲路径和 RAM 读写域。详见 [ECP5 整板原语阶段记录](progress/stage-macos-ecp5-board-primitives.md)。

Strict CDC 策略 264 解析 Diamond LPF 的源同步 `CLOCK_TO_OUT`，分别核验发起侧与 `CLKOUT PORT`，并识别固定相位的 ECP5 `ODDRX1F` 转发时钟。详见 [Colorlight 转发时钟阶段记录](progress/stage-macos-colorlight-forwarded-clock.md)。

Strict CDC 策略 265 保留 Diamond LPF 时钟的已核验输入别名与固定 ECP5 PLL 源关系，记录周期冲突。详见 [Diamond LPF 时钟来源阶段记录](progress/stage-macos-lpf-pll-ancestry.md)。

Strict CDC 策略 266 保留冲突的生成器周期供复核，并阻止依赖这一周期的时序表达式和 Tcl 条件生效。详见 [生成器周期核验阶段记录](progress/stage-macos-generator-period-evidence.md)。

桌面视图、HTML 和 JSON 为跳过的主输入到寄存器连接显示输入位与接收时钟边沿。详见 [跳过输入的采样证据阶段记录](progress/stage-macos-skipped-input-capture.md)。

Strict CDC 策略 267 核对虚拟输入时钟的实际采样时钟族，保留有歧义的同频跨域路径。详见 [虚拟输入时钟阶段记录](progress/stage-macos-virtual-clock-binding.md)。

Strict CDC 策略 268 将未求值的 `.f` 选项纳入覆盖阻断，并逐项定位源文件与行号。详见 [文件清单选项阶段记录](progress/stage-macos-strict-file-list-options.md)。

Strict CDC 策略 269 识别 `.f` 的 `-v` 文件，并将其实例用于 CDC 分析。未实例化的库模块保持独立于自动顶层选择。详见 [Verilog 库文件阶段记录](progress/stage-macos-file-list-verilog-libraries.md)。

Strict CDC 策略 270 根据 `.f` 的 `-y` 和 `+libext+` 按需加载 Verilog 库。项目浏览器显示实际加载的文件，缺失目录触发验收阻断。详见 [Verilog 库目录搜索阶段记录](progress/stage-macos-file-list-verilog-library-search.md)。

Strict CDC 策略 271 独立报告多位跨域路径的提前顶层输出。总线一致性豁免仍保留 CDC-002，显式豁免该旁路后仍可检查未验证的总线协议。详见 [多位输出旁路阶段记录](progress/stage-macos-bus-output-tap-waivers.md)。

Strict CDC 策略 272 对同时存在结构问题的 Gray 同步器保留源端步长检查。CDC-002 豁免可覆盖提前输出违规，未验证的 Gray 步长继续阻断严格验收。详见 [Gray 协议豁免阶段记录](progress/stage-macos-gray-step-waivers.md)。

Strict CDC 策略 273 支持从 VHDL 实例按需搜索 Verilog 库，并检查库内的跨域路径。找不到模块时仍按工程设置处理黑盒。详见 [混合语言库搜索阶段记录](progress/stage-macos-mixed-library-search.md)。

Strict CDC 策略 274 对 VHDL 实例匹配到多个仅大小写不同的 Verilog 定义报错，并给出所有候选位置。详见 [混合语言名称歧义阶段记录](progress/stage-macos-mixed-binding-ambiguity.md)。

Strict CDC 策略 275 检查 VHDL 映射到 Verilog 端口和打包结构体字段时的名称歧义，防止声明顺序掩盖第一拍旁路。详见 [混合语言端口绑定阶段记录](progress/stage-macos-mixed-port-ambiguity.md)。

Strict CDC 策略 276 保留 VHDL 直接位置参数对应的 Verilog 大小写和声明顺序，区分仅参数名大小写不同的展开请求。具名 open 关联也核对唯一性。详见 [混合语言位置参数阶段记录](progress/stage-macos-mixed-positional-parameters.md)。

Strict CDC 策略 277 支持文件清单中的 -I 头文件目录和 -D 宏定义，覆盖紧贴和分开的参数写法。详见 [文件清单短选项阶段记录](progress/stage-macos-file-list-short-options.md)。

已解析文件清单排除预处理器内部缓冲区，同时保留真实头文件和转换编码后的源文件。详见 [文件清单展示阶段记录](progress/stage-macos-parsed-file-inventory.md)。

macOS 的 Verilog、SystemVerilog 和 VHDL 输入诊断区分缺失路径、非普通文件与系统读取错误，并在诊断位置记录源文件路径。详见 [HDL 源文件诊断阶段记录](progress/stage-macos-hdl-source-diagnostics.md)。

macOS 本地构建可将可执行文件、测试产物和应用打包临时文件写入独立的临时卷。发布应用仍保存在构建树内。详见 [macOS 临时卷构建阶段记录](progress/stage-macos-build-scratch.md)。

macOS 本地包更新 Qt 运行时，并用 Finder 的启动路径核对主窗口。CDC 原理图和导出的 SVG 突出发起端、接收端及所选路径，直接标出时钟关系和同步证据。详见 [macOS 启动与原理图阶段记录](progress/stage-macos-launch-and-schematic.md)。

macOS 的 Clock Domains 面板新增 Clock Tree，可按主时钟查看派生链、切换时钟族、定位寄存器分组和导出 SVG。详见 [时钟域拓扑阶段记录](progress/stage-macos-clock-topology.md)。

macOS 的 Relations 支持按时钟名查找发起端与接收端，直接定位矩阵单元格并核对双向时序依据。Clock Tree 可打开主时钟到派生时钟的关系。详见 [时钟关系复核阶段记录](progress/stage-macos-clock-relations-review.md)。

macOS 可从 Relations 的矩阵单元格查看该方向的 CDC 路径，并保留路径级关系与时序例外。详见 [时钟关系到路径的阶段记录](progress/stage-macos-clock-relation-paths.md)。

macOS 的 CDC 路径详情可打开对应方向的关系矩阵，也可在时钟树中定位并高亮发起、接收时钟。详见 [CDC 路径到时钟依据的阶段记录](progress/stage-macos-path-clock-evidence.md)。

macOS 时钟树增加时钟族摘要、可读缩放和待复核跳转，SVG 包含可独立阅读的摘要和图例。Relations 的双向依据可定位到原始约束。详见 [时钟域图与约束复核阶段记录](progress/stage-macos-clock-tree-readability.md)。

macOS 的时钟树 SVG 可在 Quick Look 按视口容纳宽图和长图。详见 [时钟树 SVG 预览阶段记录](progress/stage-macos-clock-tree-svg-compat.md)。

macOS 时钟树在时钟族和时钟卡片上显示 CDC 违规及待复核路径数，可打开对应路径范围并恢复上一次筛选。详见 [时钟树 CDC 路径复核阶段记录](progress/stage-macos-clock-tree-cdc-findings.md)。

macOS 时钟域图可切换到 CDC Flows，按发起和接收时钟显示方向、违规及待复核数，支持路径跳转和当前页 SVG 导出。详见 [时钟域方向图阶段记录](progress/stage-macos-clock-tree-cdc-flows.md)。

macOS 的 CDC Flows 支持全工程范围、时钟名搜索和路径状态筛选。方向图、打开的路径和 SVG 使用同一筛选。详见 [CDC 方向筛选阶段记录](progress/stage-macos-clock-flow-search.md)。

macOS 重跑当前工程时保留方向图筛选，并根据新分析恢复时钟方向和路径选择。详见 [时钟复核刷新阶段记录](progress/stage-macos-clock-review-rerun.md)。

macOS 的 CDC 方向图在窄面板中按宽度适配发起端和接收端，重跑后可恢复手动缩放和拖动位置。详见 [时钟图视口阶段记录](progress/stage-macos-clock-viewport.md)。

macOS 的 CDC Flows 可将全部匹配方向导出为带索引的离线 HTML，图形使用分页面的 SVG。详见 [全量方向图导出阶段记录](progress/stage-macos-clock-flow-report.md)。

macOS 的路径详情可定位并高亮 CDC Flows 中的对应箭头。筛选范围外的方向可临时查看并返回原筛选和页码。详见 [CDC 路径定位阶段记录](progress/stage-macos-clock-flow-navigation.md)。

macOS 的 CDC Flows 分开标出每个方向的违规和待复核数量，仅待复核的方向显示虚线。应用、SVG 和离线 HTML 采用相同的排版。详见 [CDC 方向图结果标记阶段记录](progress/stage-macos-clock-flow-verdicts.md)。

macOS 的多页 CDC Flows 分开显示本页和所有匹配方向的路径数，并在 SVG 和离线 HTML 中保留两种计数。详见 [CDC 方向图分页计数阶段记录](progress/stage-macos-clock-flow-page-totals.md)。

macOS 的 CDC Flows 可以分别按发起和接收时钟组合搜索，图区分正向与反向跨域，导出保留当前搜索条件。详见 [CDC 两端筛选阶段记录](progress/stage-macos-clock-flow-endpoint-filters.md)。

macOS 的 Clock Tree 可按时钟名跨族搜索，定位并高亮时钟，同时跳转到对应寄存器分组。选中的时钟在 SVG 中也以加粗边框标出。详见 [时钟树搜索阶段记录](progress/stage-macos-clock-tree-search.md)。

macOS 本地开发新增 `opencdc-macos-app` 目标，生成可从 Finder 启动的自包含应用，并在更新前验证 Cocoa 和签名。详见 [开发构建启动阶段记录](progress/stage-macos-development-launch.md)。

macOS 源码查看器在文件时间戳不足以识别快速编辑时核对实际内容，确保跳转和复核打开当前文本。详见 [源码导航内容校验阶段记录](progress/stage-macos-source-file-revalidation.md)。

macOS 的 Clock Tree 支持导出选中时钟、直接源和直接派生时钟的独立 SVG，便于在较长的时钟树中复核局部关系。详见 [所选时钟 SVG 阶段记录](progress/stage-macos-clock-tree-context-svg.md)。

macOS 的 Clock Tree 可在应用内查看同一张局部图，点选相邻时钟继续浏览，并返回原来的时钟族位置和缩放。详见 [时钟树局部查看阶段记录](progress/stage-macos-clock-tree-context-view.md)。

macOS 的 Relations 矩阵可直接定位 CDC Flows 的对应方向。方向图展示该时钟对的违规和待复核发现，并支持返回原筛选。详见 [矩阵到方向图阶段记录](progress/stage-macos-relation-clock-flow.md)。

macOS 的 CDC Flows 可通过箭头菜单打开同一发起端和接收端的时序依据，并保留已有方向筛选和视口。详见 [方向图到时序依据阶段记录](progress/stage-macos-flow-clock-relation.md)。

macOS 的离线 CDC Flows 报告支持按时钟名查找方向，选中结果后可跳转并高亮对应的 SVG 箭头。详见 [离线方向索引阶段记录](progress/stage-macos-flow-report-direction-index.md)。

macOS 的 CDC Flows 可将高亮方向连同整页导出，也可导出仅包含一个方向的 SVG，并保留其违规和待复核状态。详见 [所选方向 SVG 阶段记录](progress/stage-macos-flow-selection-svg.md)。

macOS 的 Clock Tree 在时钟卡片和摘要中区分违规与待复核路径数。完整时钟族和直接连接视图的 SVG 使用同一标记。详见 [时钟树状态标记阶段记录](progress/stage-macos-clock-tree-findings-badges.md)。

macOS 的时钟树摘要和时钟卡片菜单可按违规或待复核打开 CDC Paths。退出该范围后恢复原路径筛选。详见 [时钟树状态复核阶段记录](progress/stage-macos-clock-tree-status-navigation.md)。

macOS 的直接连接图将列标题固定在图的滚动区域上方，横向移动和缩放时继续对齐相应列。详见 [直接连接图列标题阶段记录](progress/stage-macos-clock-context-headings.md)。

macOS 重跑同一工程时重新匹配时钟树的复核范围和选中路径，保留违规或待复核筛选。详见 [时钟树复核刷新阶段记录](progress/stage-macos-clock-tree-review-rerun.md)。

macOS 的时钟树和 CDC 方向图在长名称缩略显示相同时显示有区别的层级片段。Cam2DVI 的四条 DDR 数据通道可从卡片和 SVG 直接区分。详见 [长时钟名阶段记录](progress/stage-macos-clock-name-readability.md)。

macOS 的 CDC Flows 可从箭头菜单打开对应反向。若筛选隐藏了该方向，可临时查看并返回原箭头、分页和筛选。详见 [反向 CDC 导航阶段记录](progress/stage-macos-reverse-cdc-direction.md)。

macOS 的 CDC Flows 支持在同一张图查看一对时钟的双向箭头和各自计数，可导出同一张对比 SVG。详见 [双向 CDC 对比阶段记录](progress/stage-macos-cdc-direction-comparison.md)。

macOS 的离线 CDC 方向报告可从索引比较同一时钟对的两个方向，支持跨页并继续使用报告导出时的筛选。详见 [离线双向 CDC 对比阶段记录](progress/stage-macos-offline-direction-comparison.md)。

macOS 的离线 CDC 方向报告可将当前双向对比另存为独立 SVG，并保留报告筛选和每个方向的计数。详见 [离线对比 SVG 阶段记录](progress/stage-macos-offline-comparison-svg.md)。

macOS 的 CDC Flows 在图上方固定发起端和接收端标题，滚动时保留方向标识，缩放和横向移动时继续对齐。详见 [CDC 方向图列标题阶段记录](progress/stage-macos-flow-headings.md)。

macOS 的 CDC Flows 可单击选中方向，从图下方核对和复制完整的发起和接收时钟名，并查看当前筛选下的路径计数。详见 [CDC 方向选择阶段记录](progress/stage-macos-flow-selection.md)。

macOS 的单方向与桌面双向对比 SVG 在图下方以矢量文字显示被缩写的完整时钟名，便于在静态预览或报告中核对。详见 [SVG 完整时钟名阶段记录](progress/stage-macos-svg-full-clock-names.md)。

macOS 的时钟树 SVG 将根时钟或所选时钟的长标题完整换行，直接连接 SVG 还会列出被缩写的源时钟和派生时钟全名。详见 [时钟树 SVG 长名称阶段记录](progress/stage-macos-clock-tree-svg-names.md)。

macOS 的离线 CDC 双向对比可在预览和另存的 SVG 中显示被缩写的时钟全名，跨页的两个方向共用一个名称列表。详见 [离线对比完整名称阶段记录](progress/stage-macos-offline-full-clock-names.md)。

macOS 的离线 CDC 方向索引可以直接导出单方向 SVG，包括没有反向结果的时钟对。导出保留完整时钟名、原报告筛选和所选方向的计数。详见 [离线单方向 SVG 阶段记录](progress/stage-macos-offline-single-svg.md)。

macOS 的桌面 CDC Flows 可用键盘在筛选结果中逐条复核，跨页时保持所选箭头可见，并按 Return 打开该方向的路径。详见 [CDC 方向图键盘复核阶段记录](progress/stage-macos-flow-keyboard-review.md)。

macOS 的时钟树支持聚焦有 CDC 发现的时钟和其源时钟链，SVG 同步导出所显示的范围。详见 [时钟树聚焦发现阶段记录](progress/stage-macos-clock-tree-findings-filter.md)。

macOS 的时钟树可单独聚焦违规或待复核分支，卡片徽标、路径复核和家族 SVG 使用同一状态筛选。详见 [时钟树状态筛选阶段记录](progress/stage-macos-clock-tree-severity.md)。

macOS 从筛选后的时钟树进入局部图，浏览无发现的相邻时钟或重跑后仍可返回原筛选。详见 [局部图筛选保留阶段记录](progress/stage-macos-clock-tree-context-filter.md)。

macOS 时钟树的家族列表显示当前状态的发现数，并将匹配较多的家族排在前面。切换筛选或图形时保留所选家族。详见 [家族风险排序阶段记录](progress/stage-macos-clock-family-status.md)。

macOS 从路径详情定位 CDC 方向时，方向图、路径列表和 SVG 使用该路径的状态。通过时钟关系打开方向图时同步更新家族列表。详见 [CDC 方向状态范围阶段记录](progress/stage-macos-flow-verdict-scope.md)。

macOS 的 CDC 方向 SVG 按图宽换行显示完整的家族名和搜索条件。离线报告下载的单方向和双向 SVG 也保留完整范围。详见 [方向图 SVG 筛选文字阶段记录](progress/stage-macos-flow-svg-scope-text.md)。

macOS 的多方向 SVG 和离线报告的每张方向图在页脚列出本页缩写时钟的完整名称。详见 [多方向 SVG 全名阶段记录](progress/stage-macos-flow-page-clock-names.md)。

macOS 时钟树可从键盘沿当前可见的源时钟和派生分支移动，并按 Return 复核所选时钟的 CDC 路径。详见 [时钟树键盘复核阶段记录](progress/stage-macos-clock-tree-keyboard.md)。

macOS 的时钟图在后台生成 SVG。选定导出后可以继续浏览，文件保留发起导出时的图形和筛选。详见 [时钟图后台导出阶段记录](progress/stage-macos-clock-svg-background.md)。

macOS 的完整时钟族 SVG 在图下方列出可见分支的缩写和全名。宽图使用两列，筛选后的图只列出仍显示的时钟。详见 [时钟族 SVG 全名阶段记录](progress/stage-macos-clock-family-svg-full-names.md)。

macOS 时钟树和 SVG 的待复核卡片显示具体时序原因，包括本地时钟问题和从上游继承的时序不确定性。详见 [时钟树时序原因阶段记录](progress/stage-macos-clock-tree-timing-reasons.md)。

macOS 时钟树 SVG 的页首显示待核验时钟、CDC 违规和 CDC 待复核路径的独立计数，并汇总图中可见时钟的时序原因。详见 [时钟树 SVG 摘要阶段记录](progress/stage-macos-clock-tree-svg-summary.md)。

macOS 时钟树 SVG 将待核验时钟的完整名称与原因并排显示，优先列出当前选中的时钟。较长的列表可在图下继续查看。详见 [时钟树 SVG 待核验索引阶段记录](progress/stage-macos-clock-tree-timing-index.md)。

macOS 时钟树按分支实际占用的列和卡片高度布置。桌面、筛选图和 SVG 共用布局，直接连接视图也按实际高度排列。详见 [时钟树紧凑布局阶段记录](progress/stage-macos-clock-tree-compact.md)。

macOS 时钟树选中派生时钟后，高亮其可见的来源链。直接连接图标出所选时钟的直接来源，SVG 保留同一路径。详见 [时钟树来源链阶段记录](progress/stage-macos-clock-source-chain.md)。

macOS 的 Clock Tree 支持导出全工程时钟族总览 SVG。图中按 CDC 违规、待复核路径和时钟时序核验数排列各时钟族。详见 [时钟族总览阶段记录](progress/stage-macos-clock-family-overview.md)。

macOS 的 Clock Tree 增加应用内 Family Overview。可直接比较各族的时钟和 CDC 状态，打开所选族的完整时钟树。详见 [应用内时钟族总览阶段记录](progress/stage-macos-native-clock-family-overview.md)。

macOS 的 Family Overview 可从违规数或待复核数直接打开对应路径，并保留总览视图。详见 [总览 CDC 路径阶段记录](progress/stage-macos-overview-cdc-review.md)。

macOS 的 Family Overview 可以打开各族的待核验时钟清单，查看核验原因和直接来源，并在完整时钟树中定位所选时钟。详见 [总览时序核验阶段记录](progress/stage-macos-overview-timing-review.md)。

macOS 时钟树支持单击卡片选中时钟，并在画布下方显示与键盘选择同步的完整名称和复制按钮。详见 [时钟树名称选择阶段记录](progress/stage-macos-clock-tree-selection-name.md)。

macOS 时钟树可从所选时钟全名旁打开该时钟的 CDC 路径，并沿用当前状态筛选。直接连接图也使用同一入口。详见 [所选时钟路径阶段记录](progress/stage-macos-selected-clock-paths.md)。

macOS 时钟树为每次分析建立时钟和时钟族的路径索引，复核时按状态读取匹配范围。详见 [时钟树路径索引阶段记录](progress/stage-macos-clock-tree-path-index.md)。

macOS 的直接连接图会按可用高度适配所选卡片，短面板也能完整显示卡片边框和 CDC 标记。详见 [直接连接图高度适配阶段记录](progress/stage-macos-clock-context-height.md)。

macOS 的 CDC 方向图在完整端点名区域展开后将高亮方向滚动到可见范围。短面板按所选行自动适配，键盘翻页时继续显示所选方向。详见 [CDC 方向选择视口阶段记录](progress/stage-macos-flow-selection-viewport.md)。

macOS 的 CDC 方向图用红色实线标记违规、琥珀色虚线标记待复核。混合方向用两种线型和一个箭头，桌面、SVG 与离线报告同步显示。详见 [混合方向箭头阶段记录](progress/stage-macos-flow-mixed-arrow.md)。

macOS 离线 CDC 方向索引可将时钟名搜索与违规、待复核筛选叠加，显示匹配数量，并跳转到原报告中的箭头。详见 [离线方向索引状态筛选阶段记录](progress/stage-macos-offline-verdict-index.md)。

macOS 离线 CDC 报告支持以 SVG 原尺寸查看箭头和计数。缩放时保留图中的纵向位置，方向页和双向对比共用尺寸设置，横向滚动区域支持键盘操作。详见 [离线矢量图尺寸阶段记录](progress/stage-macos-offline-diagram-size.md)。

macOS 的桌面 CDC 方向图在顶部摘要用红色标记违规数、用琥珀色标记待复核数。当前页和筛选总数各自对应一行。详见 [CDC 方向图摘要阶段记录](progress/stage-macos-cdc-summary-badges.md)。

macOS 包声明专用的 `.ocdc` 项目类型，并处理 Finder 的项目打开事件。应用冷启动和运行中都可接收文件，再通过现有后台流程加载和分析。详见 [macOS 文件打开阶段记录](progress/stage-macos-finder-project-open.md)。

macOS 打开工程失败时，消息面板会选中错误。HDL 读取失败时，状态栏明确显示分析在 CDC 前停止。工程清单解析失败时，报告注明当前显示的是上一份结果。详见 [macOS 工程打开恢复阶段记录](progress/stage-macos-project-open-recovery.md)。

macOS 时钟图在存在未检查范围时显示常驻提示，并提供报告入口。切换时钟树、方向图、族概览和空筛选结果时保留工程级提示。详见 [时钟图覆盖提示阶段记录](progress/stage-macos-clock-coverage-notice.md)。

macOS 独立时钟 SVG 在底部显示工程级未检查范围，自动换行并扩展画布，保留原图坐标。详见 [SVG 覆盖提示阶段记录](progress/stage-macos-svg-coverage-footer.md)。

macOS 离线方向报告在摘要和分页图中保留工程级覆盖提示。单方向下载和双向对比的 SVG 同步携带未检查范围。详见 [离线方向覆盖阶段记录](progress/stage-macos-offline-coverage.md)。

macOS 离线方向报告标明工程、顶层、分析时间和工具版本。浏览器下载的单方向及对比 SVG 保留同一份分析来源。详见 [离线报告来源阶段记录](progress/stage-macos-report-origin.md)。

macOS 桌面直接导出的时钟 SVG 同步标注工程、顶层和分析时间。无覆盖缺口时显示中性来源栏，有缺口时与原警示合并。详见 [独立 SVG 来源阶段记录](progress/stage-macos-svg-origin.md)。

macOS 提供可选的“从工程文件夹打开”入口，先选择目录，再选择项目文件。取消时保留现有工程与结果，成功后进入后台分析。详见 [工程文件夹打开阶段记录](progress/stage-macos-project-folder-open.md)。

macOS 后台打开和重载工程时会标明等待读取的工程文件或嵌套清单。取消和关闭不再等待这些文件的系统读取返回，旧任务不会覆盖新结果。详见 [macOS 工程读取取消阶段记录](progress/stage-macos-project-read-cancel.md)。

macOS 加载工程时，解析 JSON、大型文件清单和长选项也会检查取消请求。中断后可重新加载完整配置。详见 [工程清单解析取消阶段记录](progress/stage-macos-file-list-parse-cancel.md)。

macOS 新建工程和厂商工程首次保存时默认使用 Finder 可打开的 `.ocdc` 文件名。已有项目另存时保留原文件名作为建议，也接受明确填写的 `.ocdc.json`。详见 [macOS 工程保存阶段记录](progress/stage-macos-finder-project-save.md)。

macOS 的本地开发包支持先验证签名、启动和退出，再替换已发布的本地应用。临时打包可落在独立卷。详见 [macOS 启动验证发布阶段记录](progress/stage-macos-checked-deployment.md)。

Strict CDC 策略 278 拒绝文件清单中缺失参数的 +incdir 和 +define，并定位原嵌套清单行。无值宏与空值宏仍可参与实际 HDL 预处理。详见 [缺参校验阶段记录](progress/stage-macos-file-list-empty-options.md)。

Strict CDC 策略 279 将复位链的提前顶层输出纳入 CDC-006，共享字寄存器与复位分组保留失败成员。Verilog、VHDL、独立仿真与局部豁免对照见 [复位输出深度阶段记录](progress/stage-macos-reset-output-depth.md)。

复位输出候选改为先保存位身份和未验证标志，在确认外部读者后再构造完整诊断。262,144 位合成内部银行的峰值 RSS 中位数降低 71.1%，CDC 报告保持一致。测量范围及对照见 [候选内存阶段记录](progress/stage-macos-reset-candidate-memory.md)。

Strict CDC 策略 280 按位核对复位链覆盖，避免混合字中的普通数据位被旁边的同步链掩盖。沿用普通复位风险和完整字豁免语义，原位保持与不变位不会新增风险。详见 [复位字覆盖阶段记录](progress/stage-macos-reset-word-coverage.md)。

macOS 在工程文件读取等待时直接提供文件夹选择与原工程重试，取消保留结果，后到文档和关闭撤销旧请求。验证与系统读取未解决边界见 [工程文件夹恢复阶段记录](progress/stage-macos-project-folder-recovery.md)。

macOS 原生打开验证在超时时显示阶段与实际等待文件，已把 Desktop 复现定位到嵌套 project.f 读取。系统访问根因仍未确认。详见 [原生打开状态阶段记录](progress/stage-macos-native-file-open-status.md)。

未验证协议在 macOS 可读结果中采用需要审查的判定，统一路径筛选、时钟流图、原理图、SVG/HTML 及审查计数，保留原始规则状态与机器接口。详见 [协议审查展示阶段记录](progress/stage-macos-protocol-review-presentation.md)。

策略 281 拒绝工程根字段、源对象和约束对象中的未知配置，避免 parameters 拼写错误被忽略而分析默认硬件。完整配置在展开清单前校验；反例、仿真和回归见 [工程字段阶段记录](progress/stage-macos-project-fields.md)。

策略 282 阻断工程 JSON 路径和文件清单中的嵌入 NUL，避免系统读取截断前缀后误分析其他输入。位置、零依赖读取、旧版严格通过反例及 1,139 项回归见 [路径 NUL 阶段记录](progress/stage-macos-project-path-nul.md)。

macOS 保存、导出和恢复入口在任何写入前拒绝嵌入 NUL，防止系统截断路径后覆盖已有文件；报告保护列表同时修正临时路径生命周期。详见 [输出路径校验阶段记录](progress/stage-macos-output-path-nul.md)。

macOS 工程和豁免保存改为在目录/.. 规范化之前验证原始路径，避免异常目录被消解后绕过 NUL 校验。复现与正反对照见 [保存路径规范化阶段记录](progress/stage-macos-save-path-normalization.md)。

macOS 命令行将未验证协议计入审查状态，路径标签、总计与时钟对保持一致，并保留原始规则证据。JSON/CSV 与严格退出码不变；见 [CLI 协议审查阶段记录](progress/stage-macos-cli-protocol-review.md)。

新增第一拍输出表达式审查：独立真值表驱动 244 个旁路正例及 4 个正常/常量对照，覆盖布尔运算、条件选择、动态查表和正负下标方向。未发现新漏报，见 [输出表达式审查记录](progress/stage-macos-output-expression-audit.md)。

macOS 时钟图的覆盖警示支持按类别直接定位跳过连接、未解析寄存器和报告详情；新结果与清空结果会撤销旧范围链接。详见 [时钟覆盖定位阶段记录](progress/stage-macos-clock-coverage-links.md)。

macOS 新增四个挂起读取达到上限、第五次失败保留结果及释放后恢复分析的真实 FIFO 回归。Desktop 原生读取等待复测仍存在；见 [挂起读取容量记录](progress/stage-macos-pending-read-capacity.md)。

macOS 从时钟图进入未检查连接后可一键返回现有图，保留搜索、图模式、平移与缩放；报告中的无关审查、明确定位新时钟和新结果会撤销旧入口。原生 dock 的画布位置变化和窄面板覆盖警示裁切也一并修正；见 [跳过连接返回阶段记录](progress/stage-macos-skipped-clock-return.md)。

macOS 未检查连接支持当前范围内的普通文本搜索，并与实例/证据筛选组合；筛选后的源码、约束和时钟定位按原条目执行。见 [跳过连接搜索阶段记录](progress/stage-macos-skipped-connection-search.md)。


## 单拍配置的严格审查与展示

策略 283 对全局降低 minSyncStages 后接受的实际单拍结构保留显式审查，普通结构分析和逐路径豁免流程继续可用。macOS 可读结果同步显示 Needs review、时序/可靠性原因和对应的时钟方向审查，保留原始机器证据。独立的单拍、两拍、同域、显式豁免对照及原生界面证据见 [单拍验收](progress/stage-macos-single-stage-acceptance.md) 和 [单拍展示](progress/stage-macos-single-stage-review.md)。下一步继续对照可配置级数与端点实际可观察级数，扩展复位链和混合边沿的独立边界检查。


## 第一拍端口暴露与较长同步链

策略 284 扩展了最低一级配置的独立审查：即使链总长为两拍或更长，只要顶层端口实际观察第一拍，就保留单拍审查。数据、下降沿、VHDL 与复位/打包位均有正反例，数字仿真对照第一和第二目的采样。普通链长和规则状态保留，输出端口证据进入结果 notes。详见 [降低级数后的输出深度](progress/stage-macos-lowered-output-depth.md)。

## 2026-12-11：同步器输出观察点

在策略 284 的第一拍旁路检查基础上，原理图和 SVG 增加实际顶层输出节点，显示最早输出取自哪一拍。保留完整链、实际复位位和原始规则状态，不根据报告文字反推连接；输出节点可跳回声明，且不虚构接收时钟。只为当前选中路径标注一个最早观察点。详见 [输出观察点](progress/stage-macos-output-observation.md)。

## 2026-12-11：多级输出边界及报告证据

路径详情和 HTML 并列显示实际输出采样数、工程最低级数及完整识别链长；省略 SVG 时仍可检查提前输出。新增三至八拍所有抽头与常量对照的 117 工程回归，明确保留错误级 CDC-006 的退出码 3 和严格独立阻断的退出码 5。详见 [多级输出证据](progress/stage-macos-multistage-output.md)。

## 2026-12-11：复位链内部读取级数

修正三拍链第二拍已满足配置要求、同域直接驱动内部寄存器时仍报 CDC-006 的误报。保留第一拍、未满足最低级数、跨域/边沿和中间组合复位分支的失败判定；结果列出实际读取寄存器、引脚和源位的有界示例。严格策略升级为 285，完整链长保留。详见 [内部复位读取](progress/stage-macos-reset-internal-readers.md)。

## 2026-12-11：内部复位读取原理图

将策略 285 已产生的内部读取证据接入原理图与 SVG，不从文字反推连接。显示实际使用寄存器、源位、引脚和采样级数，保留目标真实时钟/边沿及源码定位；视图以可读比例聚焦使用分支，Fit 与导出保留全图。详见 [内部读取原理图](progress/stage-macos-reset-reader-schematic.md)。

## 2026-12-11：宽复位链查询规模优化

对宽寄存器消费者建立有界生命周期的源位区间索引，保持候选顺序、完整报告和严格策略 285。可重复生成的 64,000 位三拍链由 6.48 秒降至 0.17 秒，标量对照耗时基本不变；新增稀疏/密集/提前终止/取消及生成器首拍反例。数据、内存和验收边界见 [阶段记录](progress/stage-macos-reset-consumer-index.md) 与 [性能基准](benchmarks.md)。

## 2026-12-11：复位链同步装入旁路

策略 286 补齐 IR 同步装入从 D 引脚剥离后的复位释放检查。明确提前释放报 CDC-006/退出 3，不确定 X 值保留审查/严格退出 5，同步断言和正常两拍保持通过。96 个 Verilog/VHDL 工程覆盖不同位置、断言值和打包高位；见 [阶段记录](progress/stage-macos-reset-stage-controls.md)。

## 2026-12-11：等价同步控制与宽字事实缓存

策略 287 对下一同步级的共享控制逐位证明整字等价，再排除重复扇出。结果保留实际控制与证明原因；复位识别阶段按寄存器缓存控制事实，避免宽条件逐位展开。新增部分位、原始旁路、外域读取、顶层第一拍与 128 位对照，见 [阶段记录](progress/stage-macos-reset-equivalent-controls.md)。

## 2026-12-11：等价控制的原理图表达

沿用策略 287 的类型证明复用实际同步级节点，独立绘制控制虚线和普通数据线，并说明不增加采样级。短等价链自动完整适配，保留普通分支、失败状态、位信息和源码定位。338 工程完整报告与严格退出码保持，见 [阶段记录](progress/stage-macos-equivalent-control-schematic.md)。

## 2026-12-11：复位识别深度与最低级数分离

策略 288 独立识别至多 64 级复位链，保留最低级数 1–8 的配置范围。正常长链可通过，已识别后部的同步装入旁路报错；真实延续超过上限时保留未验证条件、首个未检查寄存器和尾部风险，严格验收继续阻断。实际输出深度和单拍独立审查保持。长链原理图聚焦输出或识别末端，避免全图自动缩成不可读文字。详见 [阶段记录](progress/stage-macos-reset-recognition-depth.md)。

## 2026-12-11：数据链深度与末端使能

策略 289 将数据链独立识别至 64 拍，修正超过八拍的输出证据缺失和末端同步使能被误判为单拍的问题。同步使能数据保留协议时序审查，超过 64 拍的真实延续明确记录未检查范围，严格模式阻断；目的时钟/边沿、使能寄存器截止、第一拍输出和常量对照保持。360 工程与既有 626 工程对照见 [阶段记录](progress/stage-macos-data-recognition-depth.md)。

## 2026-12-11：未检查范围与规则结论分开说明

macOS 详情、提示和 HTML/CLI 共享审查原因，先显示实际识别范围及单拍要求，再说明规则检查结果，避免需要审查的路径旁出现 safe 提示。真实违规、风险、豁免和完整未验证条件继续保留。986 工程机器报告与严格策略 289 不变，见 [阶段记录](progress/stage-macos-review-reasons.md)。

## 2026-12-11：Desktop 原生读取复测与验证工具

同一 b9a726f 应用在原 Desktop 嵌套清单样例上，首次后台原生检查仍复现 open() 等待；随后直接与原生交互验证成功，用户确认没有点击授权或选择文件夹，之后两次后台冷打开均通过。保留启动上下文差异与未确认根因，不将该现象写成读取算法修复。新增显式 --interactive 验证、实时阶段及未完成检查的失败保护；详见 [阶段记录](progress/stage-macos-desktop-input-audit.md)。


## macOS 文件列表打开回归补齐（2026-12-11）

文件打开测试的“缺失 HDL”反例现在同步替换原始 `.f` 声明，避免保留有效文件列表导致误报失败；新增两级文件列表的完整打开、错误提示与恢复回归。产品读取实现及 CDC 策略 289 不变，已交付 `b9a726f` 包不变。验证结果见[阶段记录](progress/stage-macos-file-list-open-regression.md)。


## 同步链检查边界源码定位（2026-12-11）

路径详情为识别上限提供末个已检查级与首个未检查级的源码入口，直接使用分析器已知实际寄存器的位置，支持 packed vector。检查条件、JSON/CSV 与策略 289 不变；结果缺少源码位置时明确保留限制。验证和交付见[阶段记录](progress/stage-macos-recognition-source-navigation.md)。


## 待读取输入的文件夹恢复（2026-12-11）

当 `.f` 位于工程清单以外的目录时，恢复对话框现在默认打开实际待读取输入的父目录，随后仍重试原工程。原生 Desktop 等待的根因和真实文件夹选择效果仍待独立验证；不得把 UI 状态测试当作系统访问问题已修复。见[阶段记录](progress/stage-macos-waiting-input-folder-recovery.md)。


## 重定时限定数据与公共复位保护（2026-12-11）

策略 290 补齐延迟有效信号经过同步清零及 AND 掩码后的限定数据识别；协议时序仍未验证，严格模式继续阻断。真实 Chiplab 回归要求公共复位不能代替数据有效协议，且已有选择器/握手优先。最终证据见[阶段记录](progress/stage-macos-retimed-qualifier.md)。Desktop 原生访问仍为独立待验证项。


## 限定信号捕获时钟保护（2026-12-11）

策略 291 要求数据限定信号已经同步到与实际捕获时钟兼容的时钟家族，不能把同步到第三个独立/未知时钟的有效信号当作接收域的同步限定。显式已知派生同步关系继续支持；未验证协议时间不变。来源及验收见[阶段记录](progress/stage-macos-qualifier-capture-clock.md)，实际重定时控制路径的图形展开已在后续[展示阶段](progress/stage-macos-qualifier-control-evidence.md)实现。

本轮补齐限定控制的寄存器级证据，绘图、详情和报告共同显示实际位、时钟、控制状态及逻辑依赖，达到展示预算时提示不完整；规则与严格验收不变。后续继续改善复杂协议结构的可读性，并定位独立的 Desktop 原生访问等待问题。

macOS 同路径读取重试增加完成屏障，防止重复取消把四个系统读取名额耗尽；重试必须重新读取当前文件。初次 Desktop 系统 open 等待的根因仍未确认，后续继续定位。见[阶段记录](progress/stage-macos-pending-read-retry.md)。

macOS 明确选择文件夹后可重新读取当前文件，不再被旧系统调用阻止；旧调用仍占用四个读取名额。1211 项 CTest 分组覆盖及实际 DMG 恢复验证通过；Desktop 原生暖打开仍可等待，623e3f1 仅作候选包，不替换 Latest。见[文件夹恢复验证记录](progress/stage-macos-folder-recovery-fresh-read.md)。

macOS 原生工程打开检查可用 `OPENCDC_MACOS_CHECK_DIAGNOSTICS` 保存超时阶段和自有实例的有界调用栈采样。真实 FIFO 反例保持退出 1，正常 Desktop 冷暖打开退出 0；历史间歇等待尚未根治。见[原生打开诊断记录](progress/stage-macos-native-open-diagnostics.md)。
