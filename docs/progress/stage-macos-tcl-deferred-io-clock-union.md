# 在建域后核对 I/O 延时的参考时钟

基线为本地提交 `8088c15`，OpenCDC 0.96.1、Strict CDC 策略 125。最小工程在声明 A 前查询寄存器 `q_reg/C` 上的时钟，声明 A 后将该查询与 `[get_clocks A]` 合并，再用于三个输入端口的延时约束。基线按 Tcl 查询对象的数量拒绝这条约束，返回 1，三个输入失去源时钟域。

策略 126 将同一 `-clock` 操作数中的时钟候选一并交给时钟模型解析。模型按实际时钟身份核对唯一性，并保留各候选的物理追踪、筛选和声明身份。最小工程返回 0，所有输入都有源时钟域。专项测试覆盖带 `-reference_pin` 的输入延时、合并查询解析后检出一条真实输出跨域、两个实际成员、同名时钟替换后的失效成员，以及周期未知的筛选成员。最后三种无效约束保留各自的诊断，先前有效的输入延时继续参与分析。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`，顶层 `a5gx_mistvga_top`，器件 Arria V `5AGXFB3H4F35C4`。临时项目保留原 HDL 和三份 SDC，并追加以下约束。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set expanded [get_clocks -include_generated_clocks pci_clk -filter {NAME == pci_clk}]
set by_port [get_clocks -of_objects [get_ports lpci_clk]]
set same [add_to_collection $expanded $by_port]
set_output_delay -clock $same -max 7.0 [get_ports {lpci_ad[0]}]
```

基线在第 4 行报告 `CON-PARSE`，退出码为 1。策略 126 解析得到单一参考时钟。工程因其他原有阻断项返回 3。两版的 310 条寄存器跨域路径逐项一致，输出跨域均为零。

固定 SystemVerilog 与 VHDL 语料的 109 个原始工程配置完成对比。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 均与策略 125 一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误。本机 CTest 932 项全部通过。

只读挂载 DMG，在包内命令行和原生 Cocoa 界面复核五个专项场景，并检查 HTML 报告中的策略版本。TGZ 完整解包后再次运行命令行和 Cocoa 界面。两个包均核对 arm64 架构、应用的本地 ad hoc 签名与 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-deferred-io-clock-union-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-deferred-io-clock-union-packages"
```
