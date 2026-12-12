# 已证实无效的异步复位

基线为本地提交 `795025e`，OpenCDC 0.96.1、Strict CDC 策略 34。缩减 Verilog 工程用停钟寄存器固定复位控制的电平。时钟分析已知复位始终无效，CDC 依赖图仍追踪被封锁的无驱动信号，并把另一停钟寄存器的固定输出列为缺少时钟域的源。

策略 35 让 CDC 依赖分析复用已证实的二值复位电平。对照有效极性后，将无效分支排除于依赖图和释放序列检查。可达复位使用原始 IR 索引，路径例外仍能匹配实际的置位或清零引脚。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**892/892 项 CTest** 通过，含 CLI 和 Qt 严格验收。
- 主用例移除一条无驱动告警和一条缺少源时钟域的误报。混合复位中从 `top.live_reset` 到 `top.mixed` 的路径保留原有风险判定，`mixed_reg/PRE` 上的 `set_false_path` 仍匹配。正反例均保留固定时钟告警。
- 两级复位同步器中，额外的无效异步分支退出释放校验，实际生效的低有效复位获得 `necessary-conditions-verified` 判定。
- 对比 109 个 SystemVerilog 和 VHDL 工程配置，只有 Digilent 的同步器示例发生变化。固定提交 `0362ce72d39eebc400fdabacff706ee7fa8ad564` 中，`HandshakeData` 实例的 `aoReset` 接到 `'0'`，内部高有效复位同步器退出统计，复位同步器数由 4 降为 3。7 条 CDC 路径逐项一致。将该复位在独立对照工程接到可变的 `oSignal` 后，统计恢复为 4。109 个配置的验收结论一致。
- arm64 DMG 和 tar.gz 已生成并通过 SHA-256 校验。已校验 DMG 完整性和 Cocoa 应用的本地临时签名，在打包后的 CLI 与原生 GUI 中复核两个复位用例。Cam2DVI 默认 60 Hz 整板报告与本地基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/inactive-reset-packages"
```
