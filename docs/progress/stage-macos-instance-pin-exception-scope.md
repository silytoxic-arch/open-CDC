# 按实例引脚保留时序例外的分支范围

基线为本地提交 `92596e4`，OpenCDC 0.96.1、Strict CDC 策略 133。最小工程的两条组合分支共享同一个启动寄存器，且在另一输出处重新汇合。例外只选择左支实例的输入引脚。基线把该引脚映射到共享寄存器，豁免三个输出，Strict CDC 返回 0。

策略 134 保留例外指定的实例引脚。沿目的端依赖回查时，分别查找穿过指定引脚的来源和仍可绕过该引脚抵达目的的来源。只有同一源到目的的全部有效分支都被覆盖时，例外才能覆盖该依赖。多个独立例外可共同覆盖分支，setup 和 hold 分别核对。最小工程恢复报告右支和汇合输出，返回 5，左支仍由例外覆盖。

专项测试覆盖指定目的端口、省略目的端口、两条独立例外共同覆盖、setup 与 hold 例外覆盖不同分支，以及接收寄存器的单支与重汇聚数据。输出与寄存器级 CDC 均核对全部有效分支。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0，原板工程器件为 `GW5AST-LV138FPG676AES`。临时工程保留原工程的 DVI TX 网表、`cam2dvi_tx` 封装及已验证的两份 SDC，追加以下约束。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
create_clock -name receiver -period 31
set_output_delay -clock receiver 1 [get_ports {data_p[0] data_n[0]}]
set_false_path -from [get_pins {tx/O_tmds_data_p[0]}] -to [get_ports {data_p[0] data_n[0]}]
```

基线豁免两个输出并返回 0。策略 134 恢复报告从 `serial` 到 `receiver` 的 `data_n[0]` 输出跨域，返回 5。`data_p[0]` 继续由例外覆盖。两版时钟分析和寄存器跨域逐项一致。

109 个固定 SystemVerilog 和 VHDL 工程配置完成对比。诊断、时钟分析、CDC 报告、验收结论和建议 SDC 均与策略 133 一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误。本机 CTest 933 项全部通过。

只读挂载 DMG 后，用包内命令行、Cocoa 界面及 HTML 报告复核四个输出场景。TGZ 完整解包后复核两条例外共同覆盖的场景。两包均核对 arm64 架构、应用本地 ad hoc 签名及 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$|Instance pin exceptions cover' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/instance-pin-exception-scope-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/instance-pin-exception-scope-packages"
```
