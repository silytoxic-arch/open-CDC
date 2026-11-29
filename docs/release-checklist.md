# 本轮开发的最终验收清单

候选范围：开发计划 P0–P3（跨平台开发基线、Gowin 视频工程、Intel RX 接口、发布验证）。当前尚未完成验收；下面的“已取得证据”不代表所有提交和所有平台均已通过。

| 要求 | 已取得证据 | 剩余门禁 |
|---|---|---|
| P0：PR 可自动检查，核心/CLI 不依赖 Qt | CMake 架构检查；[上一轮 CI](https://github.com/silytoxic-arch/open-CDC/actions/runs/46263878467) Windows Debug/Release、Linux/macOS 全成功 | 最终提交重新通过全部 CI |
| P1：新的真实 Gowin 视频输入，保留原始约束与诊断 | OV5640 原始 `.gprj`，84/84 寄存器建域，0 错误/告警；固定提交的 RGB LCD/PicoTiny/OV5640 摘要检查通过 | 最终完整 SV/VHDL 语料通过；NES 跨平台差异必须定位，不能修改期望掩盖 |
| P2：RX 恢复时钟独立，数据按实际 core clock 建域 | 原始 nEXO RX 封装，4 个独立恢复域；AV/CV、多通道、等周期显式异步、改接 core clock、禁用接口、非标准模式正反例 | 最终跨平台 RX 单元与集成检查通过 |
| 完整核心回归 | 本机 Debug 706/706 通过，包含最后补充的非标准 PCS 诊断检查 | 最终 CI 通过，并解释语料差异 |
| macOS GUI/部署/归档 | Release、Qt 6.8.3、最低系统 14.0，715/715 通过；DMG/TGZ 生成；解包后的 Cocoa GUI 烟测通过 | 版本更新后重新生成最终产物，核对版本与最终源码一致 |
| Windows GUI/安装包 | 上一轮两种配置的完整 CTest 及安装部署烟测通过 | 最终 Release 的 ZIP/NSIS 构建通过；PR 的包仅作为 CI 产物，不发布 GitHub Release |
| 规模基准 | 100k：0.60 s/351 MB；1m：20.37 s/2447 MB，统计符合既有设计；环境和限制见 benchmarks | 如分析器核心后续改变影响基准，按实际影响重测 |
| 文档与版本 | stage-92/93 记录输入、错误、修复及限制；开发计划、原语与性能文档已更新 | 最终版本号、README 能力状态、阶段报告和包内版本一致 |
| 合并与交付 | [PR #1](https://github.com/silytoxic-arch/open-CDC/pull/1) 保留完整可审查变更 | 所有门禁通过后合并；提供可用产物与验证结果；不把开发包视为正式发布 |

当前正在修复的跨平台问题：相同 NES 源码，Linux 556 条路径、macOS 572 条，已同步均 58 条。`compare-nes.py` 将比较原始 CI JSON 的路径语义及统计。问题存在于接手前版本；这不免除本轮定位与修复要求。

主要复现入口：

- `ctest --test-dir <build> --parallel 8 --output-on-failure --no-tests=error`
- `bash tools/ci/sv-corpus.sh <bin-dir> <work-dir>`
- `bash tools/ci/vhdl-corpus.sh <bin-dir> <work-dir>`
- `bash tools/ci/intel-rx-corpus.sh <bin-dir> <work-dir> [固定提交检出]`
- `bash tools/ci/nes-repro.sh <bin-dir> <output-dir> [固定提交检出]`
- `python3 tools/ci/compare-nes.py <Linux nes.json> <macOS nes.json>`
- `cpack --config <build>/CPackConfig.cmake -C Release -B <output-dir>`

多驱动修复与验收证据更新见 `docs/progress/stage-94.md`。本机修复后 NES 为 680 条，最终仍须 Linux/macOS 逐路径门禁通过。
