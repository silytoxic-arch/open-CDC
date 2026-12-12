# 核对时序例外中的寄存器引脚角色

基线为本地提交 `5a2db0c`，OpenCDC 0.96.1、Strict CDC 策略 132。最小工程的 A 域寄存器驱动按 B 时钟采样的输出。`set_false_path -from [get_pins launch_reg/D] -to [get_ports timed]` 选中了寄存器的数据输入。基线把它扩大成从该寄存器 Q 输出发起的例外，隐藏输出跨域，Strict CDC 返回 0。

策略 133 在映射寄存器位前核对引脚角色。C 或 Q 可选择启动位，D、CE 与复位等输入保留各自的终点角色。引脚与所处方向不符时，报告该引脚和约束位置，并保留同一集合的有效成员。最小工程恢复报告一条 A 到 B 的输出跨域，Strict CDC 返回 5。AMD 将时钟引脚和数据输入引脚分别列为相应的时序端点。OpenCDC 继续支持选择明确的 Q 输出来匹配启动位。[AMD UG949](https://docs.amd.com/r/en-US/ug949-vivado-design-methodology/Valid-Startpoints-and-Endpoints) · [Intel Quartus II Handbook](https://cdrdv2-public.intel.com/653796/quartusii_handbook_archive_131.pdf#page=846)

专项场景覆盖 D 和 CE 起点、Quartus 引脚名称、有效 C 和 Q 起点、有效 D 终点、C 或 Q 作为终点，以及同时包含有效和无效对象的选择。静默选项下保留 Strict CDC 阻断。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`，顶层 `a5gx_mistvga_top`，器件 Arria V `5AGXFB3H4F35C4`。临时项目保留原 HDL 和三份 SDC，并追加以下约束。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set_false_path -from [get_pins {u_vga|general_clock_select|d}] -to [get_clocks clk_100]
```

策略 133 在追加约束第一行诊断 D 引脚的角色。两版均返回 3，均找到 310 条寄存器跨域和零条输出跨域，路径指纹一致。只有从 `general_clock_select` 到 `pixclk_orig` 的跨域移除了错误的时序例外标记和相应说明。

109 个固定 SystemVerilog 和 VHDL 工程配置完成对比。诊断、时钟分析、CDC 报告、验收结论和建议 SDC 均与策略 132 一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误。本机 CTest 932 项全部通过。

只读挂载 DMG 后，用包内命令行、Cocoa 界面和 HTML 报告复核九个专项场景。TGZ 完整解包后复核有效的 C 引脚起点。两包均核对 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/exception-register-pin-roles-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/exception-register-pin-roles-packages"
```
