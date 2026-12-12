# Quartus 生成时钟参考点的极性

基线为本地提交 `8920ed0`，版本 OpenCDC 0.96.1。输入主时钟周期为 10 ns，波形为 `{2 8}`。一个反相器向翻转触发器供钟，SDC 在反相器输出选择 `-edges {1 3 5}`。旧版给分频时钟报告 2 ns 上升和 12 ns 下降。Icarus Verilog 13.0 仿真实测 8 ns 上升、18 ns 下降，下一次上升在 28 ns。候选报告 20 ns 周期及 `{8 18}` 波形，两版此最小用例的 Strict CDC 均通过。[Quartus create_generated_clock](https://resources.altera.com/quartushelp/25.1/tafs/tafs/tcl_pkg_sdc_ver_1.5_cmd_create_generated_clock.htm)

策略 16 在 Quartus SDC 中用选定主时钟到达 `-source` 的极性解释边沿列表，也将该极性用于已支持的数值波形。用户声明的 `-invert` 作用于生成结果。两级反相恢复原来的极性。同一主时钟的两种极性若都能到达参考点，Strict CDC 报告歧义。双极性选择器用例中，旧版计算 16 ns 并返回 0，候选保留未知的周期和波形并返回 5。纯倍频或分频声明仍保留比例确定的周期。Tcl 的 `get_property PERIOD` 能在约束解释阶段追踪别名和单比特反相器组成的参考路径，其他路径的参考极性由完整建域阶段求解。

## macOS 验证

- Release 构建使用 macOS 15.3.1 ARM64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**857/857 项 CTest** 通过。CLI 用例覆盖显式和隐式主时钟、单次与两次反相、对反相参考点设置占空比、周期查询及双极性歧义，也对比了默认方言的原有行为。
- verilog-ethernet 固定提交 `77320a9471d19c7dd383914bc049e02d9f4f1ffb`，MIT。DE2-115 的原始 Quartus SDC、Cyclone IV E `EP4CE115F29C7` 和顶层 `fpga` 均按现有语料设置。RGMII 发送时钟仍由 ALTPLL 提供 8 ns 周期，612 个寄存器的归域、16 条寄存器 CDC 路径和 0 条输出 CDC 路径与基线逐项一致。[DE2-115 原始 RGMII 约束](https://github.com/alexforencich/verilog-ethernet/blob/77320a9471d19c7dd383914bc049e02d9f4f1ffb/syn/quartus/rgmii_io.sdc)
- SystemVerilog 和 VHDL 语料的 **109 个工程配置**完成对比。时钟模型、CDC 路径与验收结论全部一致，`CDC-UNDRIVEN` 均为 2,860 项。四个配置的诊断顺序发生变化，诊断集合一致。
- macOS ARM64 DMG 和 tar.gz 的 CLI 与本机构建逐字节一致，两个包均通过 SHA-256 校验。DMG 应用通过本地签名验证，原生 Cocoa Qt 验收与包内 CLI 的七个用例一致。包内 CLI 复测了 DE2-115 和 Cam2DVI 的默认 60 Hz 配置，时钟模型、CDC 路径及验收结论与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/source-polarity-packages"
```
