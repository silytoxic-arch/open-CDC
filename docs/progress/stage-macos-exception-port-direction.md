# 在追踪别名前核对时序例外的顶层端口方向

基线为本地提交 `2ec9463`，OpenCDC 0.96.1、Strict CDC 策略 131。最小工程让同一个 A 域寄存器驱动两个顶层输出 `monitor` 和 `timed`。B 时钟约束 `timed` 的输出延时。`set_false_path -from [get_ports monitor] -to [get_ports timed]` 被基线扩大为从内部寄存器到 `timed` 的例外，隐藏 A 到 B 的输出跨域，Strict CDC 返回 0。

策略 132 在追踪信号别名前检查所选顶层端口的方向。输出专用端口不能作起点，输入专用端口不能作终点。方向不符的成员触发带约束位置的 `CON-UNMATCHED`，同一集合中其余有效成员继续参与分析。最小工程返回 5，报告 A 到 B 的输出跨域。两版时钟及关系逐项一致。Vivado 的端点指南列出了可用的顶层端口方向，并说明其他类型会涉及路径分段。[AMD UG949 端点指南](https://docs.amd.com/r/en-US/ug949-vivado-design-methodology/Valid-Startpoints-and-Endpoints) · [Intel Quartus Tcl 参考](https://www.intel.com/programmable/technical-pdfs/683432.pdf#page=591)

专项用例覆盖错误的顶层起点和终点、有效和无效成员混合、合法的输入和双向起点、Quartus 裸端口名称及 `set_max_delay -datapath_only`。端口别名只参与有效端点的匹配。仅有不合规则成员的选择不会扩展到整个方向。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0，原板工程器件为 `GW5AST-LV138FPG676AES`。复现保留原工程的 DVI TX 网表、`cam2dvi_tx` 封装以及 `cam2dvi_tx-base.sdc` 和 `cam2dvi_tx-derived.sdc`，追加以下约束。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
create_clock -name receiver -period 31
set_output_delay -clock receiver 1 [get_ports {data_p[0]}]
set_false_path -from [get_ports {data_p[0]}] -to [get_ports {data_p[0]}]
```

基线返回 0。策略 132 在第三行指出不适用的起点，恢复一条 `serial` 到 `receiver` 的输出跨域，返回 5。时钟、时钟关系和寄存器跨域逐项一致。

109 个固定 SystemVerilog 和 VHDL 工程配置完成对比。8 个配置增加 11 条 `CON-UNMATCHED`。7 个 MiSTer 工程的 `VGA_*` 终点选择包含输入 `VGA_EN`。Fuxi SoC 的 `timing.xdc` 第 37 行选中了 3 个输入作为终点，第 40 行选中了输出 `btn_key_col` 作为起点。这些配置已有其他阻断项。全部 109 个配置的验收通过与否、时钟分析、CDC 报告和建议 SDC 均一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误。本机 CTest 932 项全部通过。

只读挂载 DMG 后，用包内命令行、Cocoa 界面和 HTML 报告复核八个专项场景。TGZ 完整解包后复核有效双向端口场景。两包均核对 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/exception-port-direction-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/exception-port-direction-packages"
```
