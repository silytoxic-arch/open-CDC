# macOS 分文件寄存器采样周期核验

以本地提交 `45e25bb` 和 Strict CDC 策略 239 为基线。如果先读取寄存器 Q 输出的声明周期，后读取它的采样时钟声明，旧版可在 Tcl 中把仍未验证的周期作为数值。这会应用互斥分组或最大延迟。最终建域即使发现周期冲突，也可能已经隐藏实际跨域路径。

策略 240 将缺少采样周期证据的普通单边沿寄存器输出标为待核验。该状态可以经生成时钟主时钟关系或下一级寄存器的实际采样连接传播。若采样时钟后来得到验证，最终模型可以解析此前延期的数值限制。报告保留声明周期。Tcl 条件以执行时可用的证据求值，延期条件保留审查提示，重新查询会使用当前约束状态。

| 定向用例 | 基线 | 策略 240 |
|---|---|---|
| 先查询 20 ns Q 输出，后声明 20 ns 采样时钟 | 0 条跨域路径，最大延迟采用 20 ns | 1 条未知关系跨域路径，最大延迟待核验 |
| 先查询 40 ns Q 输出，后声明 20 ns 采样时钟 | 最大延迟立即采用 40 ns | 延期最大延迟最终解析为 40 ns |
| 先声明 20 ns 采样时钟，再查询 40 ns Q 输出 | 最大延迟立即采用 40 ns | 最大延迟立即采用 40 ns |
| 40 ns Q 输出的采样时钟最终仍无周期 | 最大延迟采用 40 ns | 最大延迟及周期证据待核验 |
| 双路 RMII 先读输出时钟和附加条件，后读取参考时钟 | 2 条测试跨域路径 | 4 条测试跨域路径 |

RMII 对照沿用 [寄存器时钟周期阶段记录](stage-macos-register-clock-period.md) 的固定 ADI 提交、转换器 RTL 与重建封装。本地对照只把原始约束中的两条参考时钟声明移到后一个文件，并在前一个文件加入依赖周期的 Tcl 条件。恢复的两条跨通道测试路径为 `launch_a → receive_b` 和 `launch_b → receive_a`。Icarus Verilog 13.0 重跑时，四路 RX/TX 时钟各记录 14 个上升沿，间隔均为 40 ns。验证范围为开放 RTL 和重建封装。

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
build/bin/opencdc_tests '[clock],[CDC-007]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 52 个用例及 752 条断言。完整 CTest 通过 1,042 项，用时 43.42 秒。采样时钟后置的测试覆盖命名查询、物理对象查询和 Quartus 周期查询。读取前后的两个 40 ns 限值分别以延期求得和直接求得的来源出现在报告中。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置和 Cam2DVI 整板网表。排除运行时间和验收策略版本后，110 项的 CLI 退出码、完整 JSON、诊断顺序和建议 SDC 均与基线一致。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，CLI、JSON、HTML 和 Cocoa 桌面应用通过 7 个定向用例，并通过 200 时钟 JSON 对照、800 时钟矩阵和后台报表导出。镜像、应用签名和 SHA-256 均通过校验。包内主程序为 arm64，最低部署目标为 macOS 15.0。

DMG 的 SHA-256 为 `29ee9e023fcbb5c6ee8326483ed06fc608fed674887e57b748db4faf5a4fbd19`。
