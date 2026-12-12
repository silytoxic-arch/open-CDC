# macOS 单拍同步审查展示

基线 23cfc1b，Strict CDC 策略 283。混合最小工程同时包含全局 minSyncStages=1 接受的单拍链和正常两拍链。基线严格模式已退出 5，single-stage-synchronization=1，但 CLI 两条路径均显示 safe，审查总数为 0，绿色图形也不会显示这一独立审查原因。

## 变更

CDC 完成结构识别后记录内部的 singleStageReviewRequired 展示事实，使用与验收相同的实际单拍结构判据。只在配置最小一级且实际同步一级时标记。reviewStatus() 在原始 Safe 时将其显示为 NeedsReview；更强的违规、风险状态保持优先级。协议未验证标记和规则豁免分别保留，豁免其他规则不能证明单拍时序可靠性。

路径列表的颜色、筛选和 tooltip、详情原因、时钟审查计数与导航、CLI 标签与摘要、原理图重点连线/端点和标题、可读 HTML 和 SVG 均沿用同一审查判定。独立 SVG 加一行具体原因并扩展页眉尺寸。正常两拍链保持 Safe；默认两级下的明确 CDC-002 豁免不受影响。

原始 CdcPath.status、规则命中、协议条件、路径指纹与 JSON/CSV 格式不变。新内部标记不序列化到机器报告；原始规则计数与审查计数保持既有区别。严格判据、阻断原因和策略 283 不变，仅共用单拍结构谓词与原因常量。

## 证据

- 增强 cli.single_stage_acceptance，混合工程在原产品上失败：严格模式退出 5，但没有 needs-review 标签、原始规则状态提示和一条审查计数。
- 新增实际 RTL 的原理图测试，核对单拍捕获端 NeedsReview、SVG 标签及具体原因，正常两拍控制仍 Safe；同时核对规则状态保留与较强状态优先级。
- 新增 gui.single_stage_review，复用协议审查的端到端检查，覆盖黄色路径行、safe/review 筛选、状态栏、时钟方向审查、受限 HTML 路径保留、原理图标题和 SVG。增加单拍原因断言，保留原有协议模式的检查。

完整 CTest 1,159 项通过（60.62 秒）；171 项桌面相关测试串行，监测峰值一个 OpenCDC，结束后无残留。最终自测另保存独立 SVG，原生 Cocoa 和 Quick Look 渲染均核对了完整原因行和绘图。混合工程的完整 JSON 排除运行时间后一致，六份 CSV 逐字节相同，两版严格退出码均为 5。SystemVerilog 65 项、VHDL 49 项真实工程汇总检查全部通过，未调整既有期望。

仅在 macOS arm64 开发和构建，其余平台暂停。日志、机器字段对照、真实语料、原生截图和安装包核验位于本地 single-stage-review 阶段目录。未推送 GitHub。Desktop 嵌套 project.f 的系统读取等待仍是已知限制。
