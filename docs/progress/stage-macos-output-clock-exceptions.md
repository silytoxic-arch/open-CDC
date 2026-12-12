# 输出时钟例外与 Strict CDC

本阶段以本地提交 `46620ff` 为基线，构建 OpenCDC 0.96.1。旧版在独立虚拟时钟与源时钟周期相同、输出只声明 `-max`、该时钟对的 setup 已被切除时，仍按源同步接口处理并通过 Strict CDC。旧版还会漏用以寄存器或输入端口为起点、以输出参考时钟为终点的例外。

Strict CDC 策略 **9** 对每个输出位使用有效的 setup、hold 检查及其参考边沿。时钟对例外切除了独立时钟的有效检查时，结果保留为异步输出跨域。对于结构上同源的时钟，setup-only 或 hold-only 例外须覆盖两个发射相位才能改变该捕获边沿的关系，保留 DDR 约束只排除特定相位配对的行为。已覆盖同一相位配对的 setup 和 hold 时沿用既有判断。明确指定源端点的例外可覆盖该源通往指定输出位或参考时钟的依赖，省略目标时也可生效。限定发射边沿仍要求有已知源时钟。策略使用有效延迟声明及静态时钟关系，实际时序裕量由 STA 验证。[AMD False Paths](https://docs.amd.com/r/2025.2-English/ug903-vivado-using-constraints/False-Paths) · [Altera DDIO 输出约束](https://docs.altera.com/r/docs/813934/25.3.1/general-purpose-i/o-user-guide-agilextm-5-fpgas-and-socs/ddio-output-register)

## 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release CTest **839/839** 通过。定向用例覆盖检查类别、边沿和参考时钟的正反例、同源 DDR、仅指定源和总线位范围。新增 Qt 冒烟用例从 Strict CDC 阻断项打开输出跨域报告。
- verilog-ethernet 固定提交 `77320a9471d19c7dd383914bc049e02d9f4f1ffb`，MIT。DE2-115 使用 Cyclone IV E `EP4CE115F29C7`，顶层 `fpga`。原始 RGMII SDC 在两个捕获边沿上声明输出延迟，并用 setup、hold 例外排除不同的相位配对。最终候选保留 **16 条寄存器跨域及 0 条 RGMII 输出跨域**。时钟分析和 CDC 结果与基线逐项一致。[DE2-115 原始约束](https://github.com/alexforencich/verilog-ethernet/blob/77320a9471d19c7dd383914bc049e02d9f4f1ffb/syn/quartus/rgmii_io.sdc)
- MiSTVGA 固定提交 `6de2899da398524183b22484d996498793a50589`。Quartus 工程为 `fpga/a5gx/a5gx_mistvga.qpf`，器件 `5AGXFB3H4F35C4`，顶层 `a5gx_mistvga_top`。主 RTL 采用 BSD 两条款许可，仓库另列出 VGA BIOS 的来源与许可。原项目有 **316 条寄存器跨域**，有效输出延迟有 130 条 setup 和 130 条 hold 的未验证依赖。独立的临时项目追加 `set_false_path -setup -from [get_registers {*flash_tristate_bridge_addressen_reg}] -to [get_clocks ssram_clk_out]` 后，旧版仍报告 260 条，策略 9 只移除该源的 25 条 setup，保留其 25 条 hold 及其余依赖。寄存器跨域逐条一致。[MiSTVGA 原始约束](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/a5gx_mistvga.sdc) · [上游许可](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)
- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**。去除策略版本字段后，时钟分析、完整 CDC 结果、RTL 和综合展开数据及 Strict CDC 判定逐项一致。`CDC-UNDRIVEN` 均为 2,860 条。4 个工程仅改变诊断排序，诊断内容和数量一致。
- 原生 DMG 中的 CLI 和 Qt 桌面程序通过 10 个定向用例。归档包中的 CLI 生成相同的验收 JSON，比较时忽略运行时间字段。DMG 内另复核了 MiSTVGA、Template_MiSTer 和 Cam2DVI。Cam2DVI 保留基线报告的诊断、时钟与 CDC 结果。应用通过本地 ad hoc 签名校验，两个包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/output-clock-exceptions-packages"
```
