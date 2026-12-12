# macOS Tcl 重读后的时钟分组范围

以本地提交 `c1cbf23` 和 Strict CDC 策略 245 为基线。Tcl 使用的时钟属性失效时，OpenCDC 重新读取约束，先前尝试执行的 `set_clock_groups` 可能被撤销。使用 `assume_sync` 的项目仍会因 Tcl 诊断被 Strict CDC 拦截，但旧版可能把先前受分组影响的时钟对当作普通未知关系，进而省略待审查路径。

策略 246 在使用 `assume_sync` 时，记录被放弃的约束求值中的分组范围。时钟名称、已解析的时钟源和查询端点重新关联到最终时钟模型。范围内仍缺少已核验关系的时钟对保留待审查路径及原约束位置。最终已核验的分组、时钟关系和时序例外优先。分组范围外的普通未知时钟对继续遵循工程的 `assume_sync` 设置。

| 定向用例 | 策略 245 | 策略 246 |
|---|---|---|
| 控制时钟属性变化，撤销 A 与 B 的互斥分组 | 在 `assume_sync` 下省略 A 到 B | 保留 A 到 B，仍按工程设置处理同一发射寄存器到无关 C 的依赖 |
| B 有派生时钟、同一目标更名或查询端点被新时钟接管 | 受影响的路径仍可能被省略 | 保留由原分组范围覆盖的路径 |
| 最终约束有已核验的异步分组 | 已核验分组生效 | 已核验分组生效，报告异步关系 |
| A 驱动两个定时输出，其中一个属于被撤销的分组 | 两个输出均被省略 | 保留分组范围内的定时输出 |
| ADI 双路 RMII 的 `assume_sync` 对照 | 0 条跨通道测试路径 | 2 条跨通道测试路径 |

RMII 对照沿用 [寄存器时钟周期阶段记录](stage-macos-register-clock-period.md) 的固定 ADI 提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f`、转换器 RTL 和重建封装。本地对照为四个 RX/TX 寄存器输出建立与 20 ns 采样时钟一致的 40 ns 声明。复现脚本随后更名一路 RX 时钟，触发依赖旧名称的互斥分组撤销。恢复的封装测试路径为 `launch_a → receive_b` 和 `launch_b → receive_a`。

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

完整 CTest 通过 1,042 项，用时 35.62 秒。CLI 定向用例覆盖单组与双组声明、物理查询、名称重绑、派生时钟、已核验的最终异步分组，以及三种未知关系策略。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，包内 CLI、JSON、HTML 和 Cocoa 桌面应用通过 14 个定向用例。200 时钟 JSON 对照、800 时钟关系矩阵和后台报表导出均通过。镜像完整性、应用签名和 SHA-256 均通过校验。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及 Cam2DVI 整板网表。排除运行时间、启动时间和验收策略版本后，110 项的退出码、完整 JSON、诊断顺序及建议 SDC 均与基线一致。

DMG 的 SHA-256 为 `5f8bd041fb4f972ff46ca6fb81fbf2dfdc916f96ef7425f336e3baf3dae5fb11`。
