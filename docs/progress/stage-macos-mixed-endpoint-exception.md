# 按实际数据依赖保留未解析的端点例外

基线为本地提交 `34fabb0`，OpenCDC 0.96.1、Strict CDC 策略 141。最小工程从 `launch` 向同一捕获域的两个寄存器传输数据。只有到 `selected_q` 的依赖经过 `u_selected/dout`。时序例外用该实例引脚选择来源，用 `PERIOD` 筛选周期未知的捕获时钟。基线在 `assume_sync` 下报告成员待核验，两条路径均未出现在 CDC 报告中。

策略 142 沿位级依赖核对含物理端点的例外。仅当时钟候选和物理端点都可能覆盖该依赖时，未核验的例外才阻止同步推断。最小工程恢复一条到 `selected_q` 的未知跨域。报告在 CDC-010 中给出约束位置。到 `other_q` 的同源旁支仍按项目的同步假定处理。恢复的路径仍按已确认的例外执行后续检查。

七个专项场景覆盖经过实例引脚、捕获寄存器的 D 引脚、未解析的最大延时、多位寄存器中的一个选定位、同源旁路、setup 输出与 hold 输出。向量场景报告宽度为一。同一依赖同时经过所选引脚和旁路时，实例引脚约束无法覆盖整条依赖。输出检查使用尚未覆盖的 setup 或 hold 检查。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0，板级工程器件为 `GW5AST-LV138FPG676AES`。临时工程使用原始 DVI TX 网表、语料的 `cam2dvi_tx` 封装和 Gowin 原语。保留定义 `pixel` 和输入延时的 `cam2dvi_tx-base.sdc`，将第二份约束更换为以下两行。此时 `serial` 为被寄存器使用但周期未知的物理时钟。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
set_output_delay -clock pixel 1 [get_ports {data_p[0] data_p[1]}]
set_false_path -from [get_clocks serial -filter {PERIOD > 0}] -to [get_ports {data_p[0]}]
```

启用 `assume_sync` 时，基线报告零条输出跨域，策略 142 报告一条从 `serial` 到 `pixel` 的未知跨域，端口仅为 `data_p[0]`。使用默认 `report` 策略时，两版都报告六条寄存器跨域及包含两个输出位的一组输出跨域。Strict CDC 在这些复现中均返回 5。报告采用 DVI TX 接口模型。

109 个固定 SystemVerilog 和 VHDL 工程配置完成基线对比。诊断、时钟分析、跨域报告、验收结论和建议 SDC 均一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

本机使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 构建启用警告即错误。专项 CLI 测试通过，本机 CTest 共 933 项通过。

只读挂载 DMG 后，通过包内 CLI、Cocoa 界面和 HTML 报告复核七个专项场景。完整解包 TGZ 后，通过包内 CLI 和 Cocoa 界面复核实例引脚选择。两包均核对 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/mixed-endpoint-exception-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/mixed-endpoint-exception-packages"
```
