# 按身份合并已确认的 Tcl 时钟成员

基线为本地提交 `a8f5340`，OpenCDC 0.96.1、Strict CDC 策略 124。最小工程分别用两个寄存器时钟引脚查找 A。两次查询返回同一时钟，`add_to_collection` 却保留了两个查询对象。Tcl 列表计数为二，`set_input_delay` 报告参考时钟超过一个并返回 1。

策略 125 按已确认的声明身份或厂商模型时钟身份合并独立查询。相同成员保留所有实际匹配的端点。合并后的单一成员可以直接作为 I/O 延时的参考时钟。未确认的选择继续在对应阶段解析。全为空的集合仍报告未匹配。不同声明即使同名也各自保留，重新查询合并结果仍可核验失效身份和原端点。

专项回归覆盖独立物理查询、字面时钟名、名称与端点混合、厂商模型、空集合、两个不同的现有时钟、延迟展开、同名声明替换及重新查询。两个有效时钟仍不能作为一个 I/O 参考。失效声明重新查询后，原源时钟和两个查询分支的三条输出跨域均保留。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`，顶层 `a5gx_mistvga_top`，器件 Arria V `5AGXFB3H4F35C4`。临时副本保留原 HDL 和三份 SDC，并追加以下约束。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set by_name [get_clocks pci_clk]
set by_port [get_clocks -of_objects [get_ports lpci_clk]]
set same [add_to_collection $by_name $by_port]
set_output_delay -clock $same -max 7.0 [get_ports {lpci_ad[0]}]
```

例子用同一参考时钟和原 7 ns 最大延时重新约束 `lpci_ad[0]`。基线在第 4 行报出 `CON-PARSE`，退出码为 1。策略 125 接受单一参考时钟，工程因其他原有阻断项退出 3。两版均报告 310 条寄存器跨域路径和零条输出跨域，路径逐项一致。

固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置完成对比。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 均与策略 124 一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建，本机完整 CTest 932 项全部通过。

只读挂载 DMG，在包内命令行和原生 Cocoa 界面复核 10 个专项用例。TGZ 完整解包后再次运行命令行与 Cocoa 界面，复测独立物理查询合并后的单一 I/O 参考时钟。两个安装包均核对 arm64 架构、应用的本地 ad hoc 签名及 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-clock-union-members-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-clock-union-members-packages"
```
