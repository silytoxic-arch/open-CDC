# OpenCDC 商业交付与定价验证

基线为 0.95.0（e2312d1）。已有跨平台构建、Windows 和 macOS 交付验证、多个厂商工程入口、真实语料、JSON/HTML/CSV 报告及豁免流程。首个待验证的客户场景是多厂商 FPGA 团队在 RTL 阶段本地分析，并把结果接入合并检查。客户试用会验证这一场景是否足以支撑收费。

| 验收项 | 可验收证据 | 现状 |
|---|---|---|
| 路径准确性与适用边界 | 用独立审查或厂商报告给已授权设计标注路径、跨域关系、严重级别及未覆盖项，逐个解释漏报与误报，保留可复现输入和结论 | 已用独立 RTL 仿真确认翻转事件丢失、第一级输出旁路、复位释放错误及顶层输出重汇聚，并核对固定真实工程的路径结果。其他结构仍需独立参考结果、注入测试和客户代表性项目 |
| CI 验收 | 在已知干净、有违规、信息不足、豁免过期等工程上复跑，核对退出状态、原因及报告结构。失败的报告仍可归档 | Strict CDC 拒绝无效豁免、被忽略的约束选项和未验证的协议条件。策略版本 3 起阻断排除了其他根模块的自动顶层选择，版本 4 增加无驱动依赖检查。见 [0.96.1 记录](progress/stage-96.1.md)、[自动选顶层验证](progress/stage-macos-auto-top-acceptance.md)和[无驱动依赖验证](progress/stage-macos-cdc-undriven-dependencies.md) |
| 规模及稳定性 | 在约定的平台和规模上重复实测耗时、内存、报告导出，以及取消和失败恢复 | 已在固定合成工程上复测运行时间，并验证百万寄存器工程的 CDC 取消。资源及验收上限仍待用客户项目验证 |
| 安装与升级 | 真实干净环境验证安装、离线启动、卸载、版本升级、签名和校验，保留可下载产物与源码对应关系 | 已有 Windows 和 macOS 安装烟测。发布签名、升级及正式分发渠道待完成 |
| 商业分发授权 | 权利人确认 OpenCDC 产品授权及贡献来源，逐个审核发布包实际包含的组件、许可证文本和对应的分发方式 | 0.95.0 仓库根目录未见产品 LICENSE。0.94.0 macOS 包只有依赖清单。已补齐默认分析构建的 7 份许可证文本，macOS CLI 归档逐字节核对通过。Qt 分发仍需要针对实际构建核对 |
| 试用与支持 | 有授权的客户项目完成导入、检查、定位及结果交接，记录工时、支持负担、问题复现和修复承诺 | 尚无客户验收或支持数据 |
| 定价与销售 | 有试用前后的工时记录，基于同等授权范围对照替代方案，并获得购买者愿意支付的证据 | 尚无经客户验证的报价。发布价格及合同条款由权利人决定 |

仓库可见性和随包产品授权属于不同证据。根目录没有 LICENSE 的发现只说明仓库没有提供明确的产品许可证文本。Qt 的开放源码许可要求还涉及实际分发方式，例如用户取得或替换相应库的能力。参见 [GitHub 仓库许可说明](https://docs.github.com/en/repositories/managing-your-repositorys-settings-and-features/customizing-your-repository/licensing-a-repository) 和 [Qt LGPL 分发义务](https://www.qt.io/development/open-source-lgpl-obligations)。

## 定价验证

先测试本地 GUI 加 CLI 的单人年度订阅，以及面向共用 CI 的团队年度订阅。这是待验证的计价方式。试用期间要记录工程导入、分析、人工归类和两种工具交叉确认所需的工时，以及规则更新、支持和维护成本。用客户自己的项目测算年度净节省工时乘以完全人工成本，再把运维和许可成本纳入报价底线。团队报价还要确认席位、CI 执行者、并发和支持范围。

替代工作流包括 Vivado 的 CDC 报告及独立的 ALINT-PRO CDC/RDC 工具。AMD 和 Aldec 的产品资料可核对对应功能，当前未取得同授权范围的商用报价。Aldec 公布的教育价格有特定适用范围。定价记录应附获取日期、币种、席位或并发数、期长、支持条款和客户购买反馈。[AMD Vivado CDC 文档](https://docs.amd.com/r/en-US/ug906-vivado-design-analysis/Reviewing-the-Clock-Domain-Crossings-Report-Sections) · [Aldec ALINT-PRO](https://www.aldec.com/en/products/functional_verification/alint-pro)
