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

## 0.96.1 本地 macOS 规模与报表验证

在 Apple M4 上复测 100k 和百万寄存器的 Release CLI 分析，以及 JSON、HTML、CSV 输出。CSV 发布阶段单独验证内存占用、输出字节和桌面导出流程。详见 [规模基准](benchmarks.md) 和 [CSV 导出阶段记录](progress/stage-macos-streamed-csv-reports.md)。

JSON 的实例树和同步器结构按条目写出。对照核验紧凑和缩进格式、两种工程规模的 JSON 内容，以及 DMG 中的导出入口。详见 [JSON 导出阶段记录](progress/stage-macos-streamed-json-evidence.md)。

桌面 CDC 路径表在两种工程规模上对照基线核验按名称排序的耗时和完整行顺序，并验证安装包内的排序及筛选。详见 [路径表排序阶段记录](progress/stage-macos-path-table-sorting.md)。

CLI 和桌面的 JSON 写入器逐条写出时钟关系及诊断。记录覆盖对称关系、两向依据不同的关系和大量独立时钟的工程。详见 [多时钟 JSON 导出阶段记录](progress/stage-macos-clock-json-relations.md)。

本地 macOS HTML 导出对照 800 时钟矩阵、100k 工程路径明细及带 SVG 的示例。用受限文件大小验证写入错误和旧文件保护。详见 [HTML 导出阶段记录](progress/stage-macos-streamed-html.md)。

本地 macOS CLI 验证安静模式的时钟对汇总，以及默认输出和 JSON 报告的逐对证据。详见 [多时钟安静模式阶段记录](progress/stage-macos-quiet-clock-summary.md)。

本地 macOS 桌面复测大量诊断下的增量筛选，覆盖原生搜索栏、Unicode 匹配及 Strict CDC 审查返回。详见 [诊断增量筛选阶段记录](progress/stage-macos-message-refinement.md)。

本地 macOS 对照多时钟模型和固定版 Chiplab 的 SDC 建议文件，并回读生成约束核对时钟关系。详见 [紧凑时钟分组建议阶段记录](progress/stage-macos-compact-sdc-groups.md)。

时钟模型共享双向判定中相同的依据。本地回归涵盖单向覆盖、复制和重置，并对照固定语料及安装包内的关系矩阵。详见 [共享时钟依据阶段记录](progress/stage-macos-shared-clock-evidence.md)。

分析会话使用同一缓冲收集诊断。复测涵盖大工程峰值内存和取消后可访问的诊断。详见 [分析诊断收集阶段记录](progress/stage-macos-in-place-diagnostics.md)。

本机复测大量指纹豁免的匹配及包内验收，并核对过期记录、通用选择器和首条命中顺序。详见 [指纹豁免阶段记录](progress/stage-macos-indexed-waivers.md)。

对照未定义变量和显式空值，核对跨域路径保留、约束诊断位置及 Strict CDC 结论。详见 [Tcl 变量读取阶段记录](progress/stage-macos-tcl-variable-reads.md)。

本地验证 Tcl 文件载入的参数错误、编码错误与 Shift-JIS 分支，并核对 Strict CDC 与包内运行。详见 [Tcl 约束载入阶段记录](progress/stage-macos-tcl-source-loading.md)。

本地验证 Tcl 脚本路径查询、嵌套载入、原始脚本及 Strict CDC 结论。详见 [Tcl 脚本路径阶段记录](progress/stage-macos-tcl-script-paths.md)。

本地核对 Tcl 标量条件的作用域、删除后状态、环境查询的阻断及包内运行。详见 [Tcl 变量存在性阶段记录](progress/stage-macos-tcl-variable-existence.md)。

本地复测 Tcl 未解析的命令替换、原始工程的诊断与跨域路径保留。详见 [Tcl 未解析命令阶段记录](progress/stage-macos-tcl-unresolved-commands.md)。

本机复测 Tcl 命令替换边界、跨域路径、嵌套约束载入和诊断行号。详见 [Tcl 命令替换边界阶段记录](progress/stage-macos-tcl-bracket-boundaries.md)。

本机核对 Tcl 命令替换错误的传播、有效空值及原始约束中保留的跨域路径。详见 [Tcl 命令替换错误阶段记录](progress/stage-macos-tcl-substitution-errors.md)。

本机复测 Tcl 索引变量、标量与数组的类型冲突、MiSTVGA 原始时钟流程及包内运行。详见 [Tcl 索引变量阶段记录](progress/stage-macos-tcl-indexed-variables.md)。

本机复测 Tcl 数组键值校验、模式查询、清理与 MiSTVGA 原始引脚配置循环。详见 [Tcl 本地数组阶段记录](progress/stage-macos-tcl-local-arrays.md)。

本机复测 Tcl 列表与字符串运算、恢复的跨域路径以及 MiSTVGA 原始引脚文本处理。详见 [Tcl 字符串与列表阶段记录](progress/stage-macos-tcl-text-lists.md)。

本机复测 Tcl 返回层级、循环退出、子脚本错误位置及恢复的跨域路径。详见 [Tcl 完成状态阶段记录](progress/stage-macos-tcl-completion.md)。

本机复测 Tcl 错误捕获、结果变量、`return -options` 重抛和 CSI2Rx 错误分支。详见 [Tcl catch 阶段记录](progress/stage-macos-tcl-catch.md)。

本机复测 Tcl 参数展开、命令首词、类型化转发和 NEORV32 原始调用。详见 [Tcl 参数展开阶段记录](progress/stage-macos-tcl-expansion.md)。

本机复测 Tcl `switch` 的分支控制、错误传播和 ADI CN0506 原始约束。详见 [Tcl switch 阶段记录](progress/stage-macos-tcl-switch.md)。

本机在 ADI CN0506 RMII 原始 RTL 上复测四个寄存器时钟引脚、约束周期差异和严格验收。详见 [寄存器时钟周期阶段记录](progress/stage-macos-register-clock-period.md)。

本机复测周期冲突下的虚拟时钟 I/O、生成时钟、Tcl 条件及脉冲审查。详见 [周期冲突传播阶段记录](progress/stage-macos-clock-period-trust.md)。

本机复测寄存器采样时钟的读取次序、延期最大延迟解析和 ADI 双路 RMII 的跨通道路径。详见 [寄存器采样周期补齐阶段记录](progress/stage-macos-late-register-period.md)。

本机复测后置时钟重定义、Tcl 周期筛选、最大延迟和 ADI 双路 RMII 跨通道路径。详见 [Tcl 周期重定义阶段记录](progress/stage-macos-clock-period-rebind.md)。

本机复测 Tcl 波形和占空比读取、同周期相位改变、派生时钟及 ADI 双路 RMII 跨通道路径。详见 [Tcl 波形与占空比阶段记录](progress/stage-macos-clock-shape-rebind.md)。

本机复测时钟重定义后的 Tcl 类型读取、命名与物理筛选、主时钟变化及 ADI 双路 RMII 路径。详见 [Tcl 时钟类型重定义阶段记录](progress/stage-macos-clock-type-rebind.md)。

本机复测时钟名称的单值与列表读取、带空格的名称、多目标时钟及 ADI 双路 RMII 的更名对照。详见 [Tcl 时钟名称重绑定阶段记录](progress/stage-macos-clock-name-rebind.md)。

本机复测 Tcl 时钟插值、相邻变量拼接、保持对象类型的单词和 ADI 双路 RMII。详见 [Tcl 时钟文本插值阶段记录](progress/stage-macos-clock-text-interpolation.md)。

本机复测 Tcl 重读撤销的分组、重新绑定的时钟端点、派生域、定时输出和 ADI 双路 RMII。详见 [Tcl 重读分组范围阶段记录](progress/stage-macos-tcl-replay-group-scopes.md)。

本机复测 Tcl 撤销的时序例外、位于同一时钟域的非目标路径、时钟重绑、定时输出及 ADI 双路 RMII。详见 [Tcl 重读时序例外阶段记录](progress/stage-macos-tcl-replay-exception-scopes.md)。

本机复测 Tcl 重读后的输入与输出时序缺口、最小和最大延迟、数据边沿、最终替换及 Gowin Cam2DVI。详见 [Tcl 重读 I/O 边界阶段记录](progress/stage-macos-tcl-replay-io-boundaries.md)。

本机复测 Tcl 重读后并行 I/O 延迟参考的覆盖，含相同数据边沿上的不同参考时钟、同一时钟的不同参考边沿及参考引脚。详见 [Tcl 重读 I/O 延迟参考阶段记录](progress/stage-macos-tcl-replay-io-references.md)。

本机复测缺失续行、无效或不支持的分组选项、重叠成员及合法分组的 SDC 建议导出。详见 [时钟分组建议导出阶段记录](progress/stage-macos-sdc-suggest-skipped-groups.md)。

本机复测总线位、层级分频器和通配分组选择器的 SDC 导出回读，含 Cam2DVI 整板网表。详见 [时钟分组成员回读阶段记录](progress/stage-macos-sdc-suggest-group-membership.md)。

本机复测 I/O 延迟、同名 `get_clocks`、基于端点的查询和时序例外的 SDC 回读，含 Cam2DVI 整板定时输出。详见 [时序参考回读阶段记录](progress/stage-macos-sdc-suggest-delay-references.md)。

本机复测收发器公开引脚、RTL 分频器的 C/Q 引脚、黑盒总线位和无法唯一定位的目标，含 SURF PGP3 GTP7 的建议 SDC 回读。详见 [时钟建议目标回读阶段记录](progress/stage-macos-sdc-suggest-clock-targets.md)。

本机复测收发器及振荡器的已知周期、派生周期、Quartus 皮秒默认单位和待填写的周期，含 SURF PGP3 GTP7 实际回读。详见 [时钟周期回读阶段记录](progress/stage-macos-sdc-suggest-clock-periods.md)。

本机用 Icarus Verilog 和 SDC 回读复测默认主时钟的分频启动边沿，含 Cam2DVI 异步控制负例。详见 [默认主时钟波形阶段记录](progress/stage-macos-sdc-suggest-default-waveforms.md)。

本机复测三级分频、上电为高的上游分频器、下降沿和反相支路，以及上游建议暂缓导出的情况。详见 [级联分频建议阶段记录](progress/stage-macos-sdc-suggest-divider-chains.md)。

本机复测输入时钟名称受现有分组保护、GTX 输出目标无法唯一定位，以及主时钟依赖经过 BUFR 的情况。详见 [分频主时钟可用性阶段记录](progress/stage-macos-sdc-suggest-master-availability.md)。

本机复测同名转义端口与总线位、SystemVerilog 和 VHDL 数组下标，以及反相分频的数组主时钟参考。详见 [输入时钟端口回读阶段记录](progress/stage-macos-sdc-suggest-primary-targets.md)。

本机复测已有生成时钟的字面与通配主时钟引用、基于物理端口的引用，以及原有主时钟绑定在建议 SDC 回读后的可见性。详见 [生成时钟主引用回读阶段记录](progress/stage-macos-sdc-suggest-master-references.md)。

本机复测延迟算式的待确认周期、寄存器捕获周期、既有最小和最大时延约束选择及 SURF GTP7 工程回读。详见 [延迟表达式周期回读阶段记录](progress/stage-macos-sdc-suggest-delay-limits.md)。

本机复测时钟周期、名称、生成属性、主时钟名称、组合筛选及生成时钟展开，含 SURF GTP7 的时钟分组回读。详见 [时钟筛选回读阶段记录](progress/stage-macos-sdc-suggest-clock-filters.md)。

本机复测 Tcl 已读取的 MMCM 周期、SURF GTP7 时钟名称和主时钟读取，并以用户已声明的周期核对正常导出。详见 [Tcl 已读时钟属性阶段记录](progress/stage-macos-sdc-suggest-tcl-readbacks.md)。

本机使用 Icarus Verilog 与 SDC 回读核对同步回绕计数器的分频边沿、非等占空比、启动相位及不规则脉冲的复核提示。详见 [同步回绕计数器阶段记录](progress/stage-macos-sdc-suggest-counter-wrap.md)。

本机复测递增和递减计数器的非零同步重载、跨重载持续为高的输出以及受其驱动的下游分频。详见 [同步重载计数器阶段记录](progress/stage-macos-sdc-suggest-counter-reload.md)。

本机复测失败时钟查询的直接消费、Tcl 变量与条件、合法空集合以及建议 SDC 回读。详见 [失败的时钟查询阶段记录](progress/stage-macos-invalid-clock-queries.md)。

本机复测嵌套对象查询、混合类型的引脚遍历、合法空集合及其 SDC 回读。详见 [失败的对象查询阶段记录](progress/stage-macos-invalid-object-queries.md)。

本机复测包含物理对象和文字的 Tcl 列表、时钟目标、引脚遍历、Quartus 集合计数及建议 SDC 回读。详见 [混合 Tcl 对象与文字阶段记录](progress/stage-macos-object-collection-members.md)。

本机复测 CSI2Rx iCEBreaker 原工程及其预打包脚本对照，覆盖多行顶层声明、条件调用、注释和文档字符串。详见 [nextpnr 时钟声明作用域阶段记录](progress/stage-macos-nextpnr-script-scope.md)。

本机复测 nextpnr 字面网络标点、升序总线位、共用物理来源的别名以及不同物理来源的歧义，包含 iCEBreaker 原工程及字面名称拼写对照。详见 [nextpnr 字面网络目标阶段记录](progress/stage-macos-nextpnr-literal-nets.md)。

本机复测 ULX3S 的 LPF 时钟及其约束副本，覆盖缺少分号、紧邻单位、重复路径端点和 Diamond 单元名格式。详见 [LPF 语句边界阶段记录](progress/stage-macos-lpf-statement-boundaries.md)。

本机复测 ULX3S 的 LPF 网络和引脚路径例外，覆盖通配目标、直连旁路、分支汇合、未匹配目标及混用端点类型。详见 [LPF 网络和引脚例外阶段记录](progress/stage-macos-lpf-block-waypoints.md)。

本机复测 ULX3S 的 LPF 总线路径例外，覆盖多行定义、按位匹配、旁路和汇合、定义冲突及无法解析的成员。详见 [LPF 总线路径例外阶段记录](progress/stage-macos-lpf-bus-exceptions.md)。

本机复测 f32c ULX3S 的 Diamond 导入，覆盖多份 LPF 同时启用、文件顺序、显式排除、重复路径及导出后重新打开。详见 [Diamond 活动 LPF 阶段记录](progress/stage-macos-diamond-active-lpf.md)。

本机复测 GW4302 REU 和 OSU Uniboard 的活动 LDC，覆盖主时钟周期、跨文件等效约束、方向性例外、冲突和不可用约束。详见 [Diamond LDC 阶段记录](progress/stage-macos-diamond-ldc.md)。

本机复测 GW4302 REU 的 ODDRXE，以及 Verilog 和 VHDL 最小用例中的 DDR 采样、正反向时钟转发和动态复位。详见 [MachXO2 ODDRXE 阶段记录](progress/stage-macos-machxo2-oddrxe.md)。

本机复测 GW4302 REU 的 `PHI2` 输入采样、时钟两种跳变、总线位、边沿例外和异步复位释放。详见 [时钟输入采样阶段记录](progress/stage-macos-sampled-clock-inputs.md)。

本机复测 Colorlight ECP5 的原始 LPF I/O 约束、SPI 边界、延后出现的参考时钟及未核验的转发输出。详见 [LPF I/O 时序阶段记录](progress/stage-macos-lpf-io-timing.md)。

本机以默认顶层复测 Colorlight ECP5 的输入缓冲、固定延迟与伪双口 EBR。详见 [ECP5 整板原语阶段记录](progress/stage-macos-ecp5-board-primitives.md)。

验证 macOS 桌面包时，从 DMG 复制 `OpenCDC.app`，在桌面会话中运行 `bash tools/macos/check-app-launch.sh /path/to/OpenCDC.app`。检查签名与主窗口，并退出此次启动的测试实例。随后手动打开 OpenCDC 和示例工程，切换 CDC 路径，核对发起和接收时钟、路径判定及同步证据，核对完成后退出。受限环境可用 Qt 的 offscreen 平台先验证 CPU 初始化。详见 [macOS 启动检查阶段记录](progress/stage-macos-launch-smoke-cleanup.md)。

时钟图改动还需在桌面会话中用实际打包的应用执行 `QT_QPA_PLATFORM=cocoa "/path/to/OpenCDC.app/Contents/MacOS/OpenCDC" --clock-topology-test`。启动检查和时钟图检查依次执行，等待各自进程退出。详见 [原生时钟图尺寸验证](progress/stage-macos-native-clock-viewport.md)。

本地开发包可用 `cmake --build --preset macos-release --target opencdc-macos-app-checked` 在发布前完成桌面启动和退出检查。非交互式发布流程仍可调用单独的打包目标。详见 [macOS 启动验证发布阶段记录](progress/stage-macos-checked-deployment.md)。

## macOS 文件清单缺参校验

策略 278 的普通和严格入口拒绝缺失 include 目录或宏名，保留原文件行号。合法的无值、空值和字符串宏保留。验证范围及完整回归见 [缺参校验阶段记录](progress/stage-macos-file-list-empty-options.md)。

## macOS 复位输出深度

策略 279 检查达到要求同步级数前的复位链外部读者。Verilog/VHDL 正反例、共享寄存器及局部豁免、RTL 仿真与 1,127 项完整回归见 [阶段记录](progress/stage-macos-reset-output-depth.md)。

## macOS 复位候选内存

延迟生成未被外部读取的复位候选诊断。策略保持 279，完整 CTest 1,128 项通过。三次交错内存测量、全部位暴露对照及语义报告比较见 [阶段记录](progress/stage-macos-reset-candidate-memory.md)。

## macOS 复位字覆盖

策略 280 的 Verilog/VHDL 正反例、来源分类、非零下标、分组和完整字豁免验证，以及 1,129 项完整回归见 [阶段记录](progress/stage-macos-reset-word-coverage.md)。

## macOS 工程读取恢复

等待状态下的文件夹恢复入口、原打开/F5 重载重试、取消、后到文档和关闭流程通过验证。完整 CTest 1,130 项通过，164 项桌面测试串行。Desktop 系统读取根因未确认，范围见 [阶段记录](progress/stage-macos-project-folder-recovery.md)。

## macOS 原生工程打开诊断

启用工程打开验证时，超时日志应标明阶段和等待输入。finished 状态不代表 Strict CDC 通过；成功打开另由工程路径回执确认。Desktop/临时目录对照与 1,130 项回归见 [阶段记录](progress/stage-macos-native-file-open-status.md)。

显式手动复测可加 `--interactive`，同时设置 `OPENCDC_MACOS_CHECK_COLD_PROJECT` 和 `OPENCDC_MACOS_CHECK_WARM_PROJECT`。该模式激活应用、允许 Launch Services 按需显示提示，每个工程观察 120 秒并持续输出等待阶段；系统提示及工程文件夹选择由实际用户完成，检查器不代点授权。默认模式继续使用 20 秒工程窗口。成功必须包括工程分析回执、同一实例的后续打开、四秒可见窗口和正常退出；仅有退出码 0 或直接启动结果不足以代替原生验证。工具拒绝未完成检查过程的零退出；Ctrl-C 会关闭自己的测试实例。对照结果见 [Desktop 读取复测记录](progress/stage-macos-desktop-input-audit.md)。

## macOS 未验证协议审查展示

核对 qualified-data 的未验证协议以黄色需要审查显示，并对照正常两拍同步器。列表、摘要、时钟跳转、原理图、SVG 和受限 HTML 保持一致；1,133 项回归及 JSON/CSV 对照见 [阶段记录](progress/stage-macos-protocol-review-presentation.md)。

## macOS 工程字段与预先校验

策略 281 的参数拼写反例、根/源/约束字段定位、无效配置零清单读取、GUI 保留旧结果、14 次 CLI 验收和 1,136 项完整回归见 [阶段记录](progress/stage-macos-project-fields.md)。

## macOS 路径 NUL 校验

JSON 路径与原始文件清单 NUL 的普通/严格退出 2、正常对照、GUI 保留结果及 1,139 项完整回归见 [阶段记录](progress/stage-macos-project-path-nul.md)。校验记录为策略 282。

macOS 同一路径等待重试应验证多次取消后其他工程仍可读取，以及等待期间文件替换后确实读取新内容；四个不同等待路径仍受容量限制。本轮 1205 项 CTest 及实际包原生测试通过，但 Desktop 原生工程打开门禁仍失败，候选包不提升为 Latest。命令及前后对照见[阶段记录](progress/stage-macos-pending-read-retry.md)。

macOS 明确选择文件夹后可重新读取当前文件，不再被旧系统调用阻止；旧调用仍占用四个读取名额。1211 项 CTest 分组覆盖及实际 DMG 恢复验证通过；Desktop 原生暖打开仍可等待，623e3f1 仅作候选包，不替换 Latest。见[文件夹恢复验证记录](progress/stage-macos-folder-recovery-fresh-read.md)。

macOS 原生工程打开检查可用 `OPENCDC_MACOS_CHECK_DIAGNOSTICS` 保存超时阶段和自有实例的有界调用栈采样。真实 FIFO 反例保持退出 1，正常 Desktop 冷暖打开退出 0；历史间歇等待尚未根治。见[原生打开诊断记录](progress/stage-macos-native-open-diagnostics.md)。
