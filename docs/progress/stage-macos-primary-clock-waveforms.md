# 主时钟声明的周期与波形验证

基线为本地提交 `873bed3`，OpenCDC 0.96.1。旧版从 `create_clock -period 10 -waveform {2 typo 8}` 丢弃非法词项，按 `{2 8}` 建立主时钟并为下游生成 20 ns 时钟。最小工程的 Strict CDC 返回 0。策略 15 给出带约束位置的 `CON-PARSE`，返回 1，且下游生成时钟的周期保持未知。

`create_clock` 在提交声明前验证周期有限且为正。显式写出的波形必须含有完整的上升沿和下降沿配对，按从首个上升沿开始的一个周期排列。合法输入包括 Vivado 10 ns 周期的 `{7 2}`、Gowin 文档的 `{5 10}` 及跨周期多边沿波形。保留有效声明中的原始边沿值，生成时钟计算时按周期展开。无效的重定义保留原来有效的时钟。命令接受 `-quiet` 和 `-verbose`，约束错误始终保留给 Strict CDC。[AMD create_clock](https://docs.amd.com/r/2022.1-English/ug835-vivado-tcl-commands/create_clock) · [Gowin Design Constraints](https://www.gowinsemi.com/upload/database_doc/372/document/5e86b34feeaee.pdf) · [Quartus create_clock](https://resources.altera.com/quartushelp/17.0/tafs/tafs/tcl_pkg_sdc_ver_1.5_cmd_create_clock.htm)

## macOS 验证

- Release 构建使用 macOS 15.3.1 ARM64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**855/855 项 CTest** 通过。回归覆盖空列表、非法词项、奇数边沿、顺序错误、重合边沿、超出周期、非有限值、重复选项和缺少周期。CLI 和 Qt 使用相同的验收结果。合法的 `{7 2}` 保留在报告中，下游边沿计算产生 15 ns 周期及 12、22 ns 边沿，拒绝重定义后结果保持一致。
- Digilent Cmod A7-35T GPIO 使用固定提交 `793bb5f4fbf4218389922627eda009fcea75440c`，器件 `xc7a35tcpg236-1`，顶层 `GPIO_demo`。原始 XDC 的 `sys_clk_pin` 保持 83.33 ns 周期及 `{0 41.66}` 波形，CDC 报告和验收保持一致。仅在复制的 XDC 中插入 `typo` 后，旧版仍保留时钟声明，候选拒绝该声明并明确报告错误。上游文件保持原样。[Cmod A7 原始 XDC](https://github.com/Digilent/Cmod-A7-35T-GPIO/blob/793bb5f4fbf4218389922627eda009fcea75440c/src/constraints/CmodA7_Master.xdc#L8)
- SystemVerilog 和 VHDL 语料的 **109 个工程配置**全部完成对比，时钟模型、CDC 结果和验收结论一致。`CDC-UNDRIVEN` 均为 2,860 项，三个配置的诊断顺序变化，诊断集合一致。
- ARM64 DMG 与 tar.gz 的 CLI 和本机构建逐字节一致。DMG 应用通过本地签名验证，并在原生 Cocoa Qt 环境通过三种主时钟验收用例，两个包均通过 SHA-256 校验。包内 CLI 复测 Cmod A7 的原始约束与故障注入用例。Cam2DVI 默认 60 Hz 配置和另行读取的 30 Hz 配置均保留上一版的时钟、CDC 和验收结果。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/primary-waveform-packages"
```
