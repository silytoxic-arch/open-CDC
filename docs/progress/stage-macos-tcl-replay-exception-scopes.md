# macOS Tcl 重读后的时序例外范围

以本地提交 `484363b` 和 Strict CDC 策略 246 为基线。在 `assume_sync` 工程中，Tcl 属性失效后重新读取约束时，先前的假路径或纯数据最大延迟可能被撤销。此前，受撤销例外影响的未知关系仍会被项目策略视作同步，寄存器路径和定时输出随之从报告中省略。

策略 247 扩展 [Tcl 重读分组范围](stage-macos-tcl-replay-group-scopes.md) 的审查机制。OpenCDC 使用原例外的方向、时钟、边沿、建立或保持检查及端点重新关联最终模型。实际依赖经过所选 `-through` 路径时，报告保留对应跨域。已撤销的例外只提供待审查范围，最终约束继续决定生效的假路径和最大延迟。相同作用范围的有效例外使用其最终状态。

| 定向用例 | 策略 246 | 策略 247 |
|---|---|---|
| 撤销 A 到 B 的时钟级假路径 | 省略 A 到 B | 保留到 B 的两条路径 |
| 在同一捕获时钟域中，例外只选择一个寄存器、引脚或支路 | 两条路径均被省略 | 只保留与例外范围匹配的路径 |
| 纯数据最大延迟随 Tcl 重读撤销 | 受影响的路径被省略 | 保留路径，原限值没有进入最终约束 |
| 例外限定下降沿或保持检查 | 撤销后省略跨域 | 保留匹配下降沿的寄存器路径，建立检查输出按原时序设置处理 |
| 最终重建了有效例外，或最终仍保留原有的单项时序检查 | 应用最终约束 | 应用最终约束 |
| ADI 双路 RMII 的定向假路径被撤销 | 0 条跨通道测试路径 | 1 条选中的跨通道测试路径 |

RMII 对照沿用 [寄存器时钟周期阶段记录](stage-macos-register-clock-period.md) 的固定 ADI 提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f`、转换器 RTL 和重建封装。四个 RX/TX 寄存器输出使用与其采样时钟一致的 40 ns 声明。复现脚本根据 RX 时钟名称选择 `launch_a → receive_b` 的假路径，然后更名该时钟。未更名的对照将路径报告为已确认例外下的异步路径。更名后，该路径在 `assume_sync` 下保留为关系未知，并附有试读例外的源码位置。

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

完整 CTest 通过 1,042 项，用时 35.41 秒。CLI 回归覆盖时钟范围、寄存器端点、`-through`、边沿、定时输出、最终作用范围相同的例外及被撤销的纯数据最大延迟。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，包内 CLI、JSON、HTML 和 Cocoa 桌面应用通过 14 个定向用例。200 时钟 JSON 对照、800 时钟关系矩阵和后台报表导出均通过。镜像完整性、应用签名和 SHA-256 均通过校验。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及 Cam2DVI 整板网表。排除运行时间、启动时间和验收策略版本后，110 项的退出码、完整 JSON、诊断顺序及建议 SDC 均与基线一致。

DMG 的 SHA-256 为 `97c08768b9aa6f5be95867bae1b0236a11ceacf8ab69c4b2791adbb8b01d970c`。
