# macOS 建议 SDC 回读与时钟分组成员

基线为本地提交 `55a06b4`。建议 SDC 为兼容 Tcl 参数格式会调整某些总线位和层级时钟的名称。回读时，新名称可能改变原有 `set_clock_groups` 的成员，意外生效的互斥关系会使原报告中的跨域路径消失。

导出按分组核对已有名称及通配选择器匹配的成员。在原有分组中加入或移除成员的候选名称改为复核提示，同时暂缓产生新的异步分组。其它时钟声明仍可导出。互为替代写法的选择器只要留住同一个成员，原有导出规则继续适用。复核提示同时出现在建议 SDC 和 HTML。Strict CDC 策略沿用 249。

| 回读场景 | 候选结果 |
|---|---|
| `b_0` 意外选中 `b[0]` | 暂缓 `b_0`，仍建议 `b_1`，保留两条跨域 |
| `b_*` 意外选中总线两位 | 暂缓两条时钟声明，保留两条跨域 |
| 分组原先选中 `b[0]`，改名将失去成员 | 暂缓 `b_0`，保留原有互斥关系 |
| `{b[0] b_0}` 或 `b*` 在换名后仍选中同一成员 | 可继续导出相关时钟声明 |
| 层级分频器 `top.u.toggle` 的候选名称 `u_toggle` 激活互斥分组 | 暂缓分频器声明，保留跨域路径 |

整板对照沿用 Sipeed 提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16` 的 Cam2DVI 网表、器件配置和原始 SDC。在另一个约束文件加入 `set_clock_groups -physically_exclusive -group clk -group ddr_dqs_0`，原始文件保持只读。初次分析有 243 条路径。旧版建议把 `ddr_dqs[0]` 命名为 `ddr_dqs_0`，回读后原本未匹配的分组生效，报告缩减为 225 条。详见 [原始整板配置和许可证](stage-sdc-clock-group-continuation.md)。

候选暂缓 `ddr_dqs_0`，继续建议其余三路 DQS 时钟声明。回读候选建议后，整板仍以相同的寄存器端点报告 243 条路径，Strict CDC 退出码仍为 5。

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 175 个用例及 2,600 条断言。单时钟用例确认在没有待核验时钟对时，HTML 仍显示被暂缓的候选名称。

完整 CTest 通过 1,045 项，用时 37.76 秒。

只读挂载 DMG 后，包内 CLI、HTML、SDC 回读和 Cocoa 应用通过八组用例，包括整板对照。200 时钟 JSON 对照、800 时钟矩阵和桌面后台报表导出也已通过。CLI 与桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及原始 Cam2DVI 整板网表。排除运行和启动时间后，110 项的分析 JSON、诊断顺序、退出码和建议 SDC 均与基线一致。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `2c57dbdab5ef975eb998be79640fdd12061f3683e9a3601d740203a08c3d60f1`。
