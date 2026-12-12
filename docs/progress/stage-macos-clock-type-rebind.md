# macOS Tcl 时钟类型重定义核验

以本地提交 `127915c` 和 Strict CDC 策略 242 为基线。此前 Tcl 可以在派生时钟被同源、同周期的基础时钟替换后，继续使用旧的 `generated` 类型或筛选结果。用旧结果建立的互斥关系可能隐藏两个最终独立的时钟域之间的跨域路径。

策略 243 将 [时钟周期、波形和占空比的复核流程](stage-macos-clock-shape-rebind.md) 扩展到 Quartus `get_clock_info -type`，以及 Tcl 已经求值的 `IS_GENERATED`、`IS_USER_GENERATED`、`IS_VIRTUAL` 和 `MASTER_CLOCK` 筛选属性。分类和已解析的主时钟名称由最终模型核验，分类可在周期未知时保持有效。后置声明使属性改变、来源失效或主时钟无法核验时，OpenCDC 重新读取约束并将相关查询延期。Strict CDC 用 `CON-TCL-DEFERRED-CLOCK-PROPERTY` 标明受影响的时钟及属性。重新读取又发现新的过期查询时，最后一遍将所有已跟踪的时钟属性查询延期。

| 定向用例 | 策略 242 | 策略 243 |
|---|---|---|
| 派生时钟被同源、同周期的基础时钟替换 | 保留互斥分组，0 条跨域路径 | 延期旧类型查询，保留 1 条跨域路径，新查询返回 `base` |
| 命名或物理集合按派生属性筛选后，时钟改为基础类型 | 旧集合计数可触发互斥 | 延期旧属性，保留跨域路径 |
| 已确认的主时钟更名，派生时钟周期保持 40 ns | 原主时钟名称仍用于分组 | 延期旧名称，派生时钟仍使用已确认的新主时钟 |
| 主时钟周期改变，名称不变 | 原主时钟筛选保留 | 原筛选保留，派生周期更新 |
| 虚拟时钟变为物理时钟 | 旧的虚拟标志或类型仍决定约束 | 延期旧属性 |
| ADI 双路 RMII 的 RX 时钟从派生声明改回基础声明 | 2 条测试跨域路径 | 4 条测试跨域路径 |

RMII 对照沿用 [寄存器时钟周期阶段记录](stage-macos-register-clock-period.md) 的 ADI 固定提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f`、转换器 RTL 和重建封装。附加 Tcl 临时为一路 RX 时钟创建 40 ns 派生声明，按其类型选择互斥分组，再在后一个文件改用同源的 40 ns 基础声明。在默认未知关系策略下恢复的封装测试路径为 `launch_a → receive_b` 和 `launch_b → receive_a`。

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[clock],[constraints]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 160 个用例及 2,126 条断言。完整 CTest 通过 1,042 项，用时 33.51 秒。CLI 回归还验证了周期未知时仍可读取声明类型，以及重读进入其他分支后出现的第二个过期类型。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，包内 CLI、JSON、HTML 和 Cocoa 桌面应用通过 13 个定向用例。200 时钟 JSON 对照、800 时钟关系矩阵和后台报表导出均通过。镜像完整性、应用签名和 SHA-256 均通过校验。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及 Cam2DVI 整板网表。排除运行时间、启动时间和验收策略版本后，110 项的退出码、完整 JSON、诊断顺序和建议 SDC 均与基线一致。

DMG 的 SHA-256 为 `8cd0dce399ad48f2c891c1649dfb9803887fcde9bd1dbd96355e61440043967a`。
