# macOS Tcl 时钟周期重定义核验

以本地提交 `854608b` 和 Strict CDC 策略 240 为基线。Tcl 可以在一个约束文件中读到 40 ns，并用该值选择互斥时钟分组或设置最大延迟。后续文件若重定义采样时钟，最终模型可能发现原来的 40 ns 已无法核验，或推导出新的周期。基线仍保留以旧值建立的约束。

策略 241 在读完全部约束后，将 Tcl 在后续声明前使用的具体周期与最终时钟模型对照。命名时钟按名称和来源核验，从物理端点推断的时钟按物理来源核验。周期变更或失去核验依据时，OpenCDC 丢弃试读的约束和诊断，重新解释脚本并延期受影响的查询。若重读进入不同分支而发现更多过期查询，最后一遍将所有 Tcl 周期读数延期。Strict CDC 报告 `CON-TCL-DEFERRED-PERIOD`，保留相应的待核验状态。同源、同周期且仍可核验的声明继续提供具体值。

| 定向用例 | 策略 240 | 策略 241 |
|---|---|---|
| Vivado 或 Quartus 先读 40 ns，再将采样时钟从 20 ns 改为 30 ns | 0 条跨域路径，采用 40 ns 最大延迟 | 1 条跨域路径，最大延迟待核验 |
| 生成时钟与推断时钟的周期从 40 ns 变为 60 ns | 旧查询仍提供 40 ns | 旧查询待核验，新查询提供 60 ns |
| 连续读取周期的分支在重读时改变 | 旧查询可以提供具体值 | 两处过期查询均被报告 |
| 参考时钟以相同的 20 ns 重新声明 | 保留互斥分组与 40 ns 最大延迟 | 保留相同分组与限值 |
| 虚拟时钟占用已推断物理时钟的显示名 | 40 ns 的物理筛选保留 | 40 ns 的物理筛选保留 |
| ADI 双路 RMII 参考时钟在后一个文件改为 20 ns | 2 条测试跨域路径 | 4 条测试跨域路径 |

RMII 对照沿用 [寄存器时钟周期阶段记录](stage-macos-register-clock-period.md) 的 ADI 固定提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f`、转换器 RTL 和重建封装。本地测试先以 10 ns 声明两个参考时钟，再读取原始约束的 20 ns 参考时钟声明。依赖周期的附加 Tcl 条件用于复现误用。恢复的封装测试路径为 `launch_a → receive_b` 和 `launch_b → receive_a`。路径计数采用默认未知关系策略。

本阶段核验 Tcl 标量 `get_property PERIOD`、Quartus `get_clock_info -period` 和 `PERIOD` 筛选。波形和占空比查询沿用现有求值方式。

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[clock],[constraints]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 160 个用例及 2,126 条断言。

完整 CTest 通过 1,042 项，用时 33.88 秒。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置和 Cam2DVI 整板网表。排除运行时间、启动时间和验收策略版本后，110 项的退出码、完整 JSON、诊断顺序及建议 SDC 均与基线一致。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，包内 CLI、JSON、HTML 和 Cocoa 桌面应用通过 9 个定向用例。200 时钟 JSON 对照、800 时钟关系矩阵和后台报表导出均通过。镜像完整性、应用签名和 SHA-256 均通过校验。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。

DMG 的 SHA-256 为 `2cb10e5c913a2a5c974a0eb7c7d98654ad0873243991358fb59c49837fe09dc8`。
