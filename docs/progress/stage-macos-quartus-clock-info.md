# Quartus 时钟信息查询与 SYSREF 约束

基线为本地提交 `6fc0918`，版本 OpenCDC 0.96.1。旧版将 `[get_clock_info -period device_clk]` 留作普通文本，导致使用该值的 `set_input_delay` 被拒绝。最小用例从 Strict CDC 退出码 1、一个跳过的输入源，恢复为退出码 0、零跳过输入源。

Strict CDC 策略 18 支持查询单个已声明时钟的 `-period`、`-waveform`、`-duty_cycle`、`-name` 和 `-type`。支持直接名称和可在解释阶段解析的时钟对象。生成时钟复用已有的主时钟、极性、相移和偏移计算。周期与波形按当前 `set_time_format -unit` 返回，可直接用在同一单位的 SDC 命令中。查询歧义、缺少目标、波形尚不可用及需要建域后才能计算的集合均会报告诊断。[Quartus get_clock_info](https://docs.altera.com/r/docs/683432/26.3/quartus-prime-pro-edition-user-guide-scripting/get_clock_info-quartus-sta)

## macOS 验证

- Release 构建使用 macOS 15.3.1 ARM64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**861/861 项 CTest** 通过。用例覆盖周期驱动的输入延迟、相移波形、反相路径上的时钟对象、ps 查询、多时钟歧义、错误对象和未知时钟。
- Analog Devices HDL 固定提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f`，约束文件采用 ADIBSD。原工程为 A10SoC 的 AD9081 FMCA EBZ，器件 `10AS066N3F40E2SG`，顶层 `system_top`。在保留原始 `system_constr.sdc` 的最小 RTL 中，用补充约束提供板级工程生成的 `tx_device_clk` 参考。4 ns 的 `device_clk` 查询恢复了 SYSREF 的时钟归属，跳过输入源由 1 降为 0。最小工程省略的板级寄存器仍有未匹配诊断，Strict CDC 的退出码由分析错误 1 变为验收阻断 5。[A10SoC 原始约束](https://github.com/analogdevicesinc/hdl/blob/c9a501d87a420d2e28aa9d931557bdb4122f3c4f/projects/ad9081_fmca_ebz/a10soc/system_constr.sdc#L47)
- SystemVerilog 和 VHDL 语料共 **109 个工程配置**。时钟模型、CDC 路径和验收结论一致，`CDC-UNDRIVEN` 均为 2,860 项。五个配置的诊断顺序变化，诊断集合一致。
- ARM64 DMG 和 tar.gz 的 CLI 与本机构建逐字节一致。两种包通过 SHA-256 校验，DMG 应用通过本地签名验证。原生 Cocoa Qt 验收与包内 CLI 的六个用例一致。包内 CLI 重跑原始 ADI SDC 的缩减用例和 Cam2DVI 默认配置，Cam2DVI 的时钟模型、CDC 路径和验收结论与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/clock-info-packages"
```
