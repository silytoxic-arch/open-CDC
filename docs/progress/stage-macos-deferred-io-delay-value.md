# 在应用 I/O 延时前核验数值表达式

基线为本地提交 `0ecd697`，OpenCDC 0.96.1、Strict CDC 策略 129。最小工程先把输入 d 的参考时钟设为 A，再用引用缺失时钟的周期表达式把参考时钟改为 B。基线没有求值便应用后一条约束，将跨域错误地判为同域，Strict CDC 返回 0。

策略 130 在完成时钟模型后，使用与最大延时相同的周期查询核验 I/O 延时表达式。无法得到有限数值时，在该条约束上报告 `CON-TIMING-UNRESOLVED-PORT-DELAY`，先前有效的 I/O 延时继续参与分析。最小工程仍以 A 为输入参考时钟，报告一条 A 到 B 的未知关系跨域，Strict CDC 返回 5。

专项测试分别验证输入延时、输出延时和参考引脚的有效替换及失败恢复。实际求值结果为零的延时能够生效。缺失时钟和除零均会触发诊断。无参考时钟的延时即使有完整的端口例外，也需要核验其数值表达式。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`，顶层 `a5gx_mistvga_top`，器件 Arria V `5AGXFB3H4F35C4`。临时工程保留原 HDL 和三份 SDC，并追加以下约束。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set amount [get_property PERIOD [get_clocks -quiet missing]]
set_output_delay -clock clk_100 -max $amount [get_ports {lpci_ad[0]}]
```

基线把 `lpci_ad[0]` 的最大输出延时改为以 `clk_100` 为参考，制造一条输出跨域误报。策略 130 在追加约束第二行报告无法核验的数值，保留原参考时钟，输出跨域从一条降为零。310 条寄存器跨域路径逐项一致，两版均因工程内其他既有阻断项返回 3。

固定 SystemVerilog 与 VHDL 语料的 109 个原始工程配置完成对比。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 均与策略 129 一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误。本机 CTest 932 项全部通过。

只读挂载 DMG 后，用包内命令行、Cocoa 界面及 HTML 报告复核七个专项场景。TGZ 完整解包后复核通过参考引脚应用已求值的延时。两个安装包均核对 arm64 架构、应用本地 ad hoc 签名与 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/deferred-io-delay-value-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/deferred-io-delay-value-packages"
```
