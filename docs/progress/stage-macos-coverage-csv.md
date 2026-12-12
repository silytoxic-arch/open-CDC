# macOS 完整未检查范围 CSV

macOS 的 CLI `--csv <directory>` 和桌面 File → Export CSV 在既有四份报告之外增加两份 UTF-8 BOM、RFC 4180 CSV。它们来自同一次不可变分析结果，不受界面搜索、时钟家族或实例筛选、HTML 预览条数限制。分析器、JSON 格式和严格策略 282 没有变化。其他平台暂停构建，原有四文件集合保留。

## skipped_connections.csv

每个跳过依赖一行，依次包含 unclocked source、unclocked destination、timed output 三类。列为 category、source、source_kind、destination、destination_kind、input、missing_clock、capture_or_reference_clock、unverified_checks、source_location、destination_location、constraint_location、black_box_drivers、driver_evidence、coverage_note。

寄存器捕获时钟包含上升/下降沿及已有的时钟状态限定；锁存器不虚构捕获沿。定时输出包含参考时钟、沿、setup/hold 检查及约束位置。黑盒驱动列用换行分隔可确认的实例、模块及位置；未加载 DesignView 的程序化结果保留 parent/child 本次分析内身份。driver_evidence 的 complete/incomplete 只描述驱动归属证据，不代表路径已验证；非黑盒为 not applicable。每一行 coverage_note 都明确写明未检查。

## unknown_module_boundaries.csv

列为 instance、module、port、connected_signal、location、coverage_note。每个可见边界连接一行，包括没有已连接信号的实例（port/signal 为空）。所有行明确说明黑盒内部路径及穿越黑盒的跨域尚未检查，不能从端口清单推断内部路径安全。

两份 CSV 在无对应结果时仍写表头。空清单不能单独证明整体分析完成，应结合分析错误、覆盖率和严格模式结果使用。

## 整组导出及恢复

六个文件使用既有输入路径保护、原子批量发布和故障回滚；任何一个目的路径冲突时不会发布部分新报告。CLI 回执从注册的文件集合生成，不再硬编码四个文件名。CSV 恢复同时支持精确的新版六文件与旧版四文件日志，不接受任意子集。新版导出前可先恢复旧日志；写入器取得锁后仍会再次验证现场，发现并发变化时保守失败。

## 验证

- 报告单元测试验证三类跳过依赖、完整与缺失黑盒驱动证据、参考时钟与下降沿、setup/hold、源/目标/约束位置、中文、逗号、引号及换行；601 个未知模块边界全部保留，最后一个无连接信号的实例不丢失。
- 实际 RTL 分析对照 JSON：黑盒驱动到正沿/负沿寄存器、锁存器及定时输出，CSV 行数与完整分析集合一致。
- CLI 中断/恢复和桌面整组回滚检查覆盖六个报告；桌面新增两个文件名各自指向工程输入的别名保护检查。
- 本地用已发布 ee3304d 安装包内的旧 CLI 真正制造四文件中断，验证 prepared、partial、complete、旧版 v1 日志、自动恢复并重新导出；新增两份旁置文件在手动恢复旧集合时保留不动。
- 未知模块用例正常分析返回 0，严格模式返回 5，均生成新清单；新文件名指向 RTL 输入时返回 2，RTL 与旧 paths.csv 保持不变。

本地证据保存在 coverage-csv 阶段目录。Desktop 嵌套 project.f 系统读取等待仍未解决，本阶段未修改系统权限。

完整 CTest 1,151 项全部通过（55.24 秒）；167 项桌面测试串行，监测峰值一个 OpenCDC 应用进程，结束后无残留。
