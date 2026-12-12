# 按适用的时序检查核对端口例外

基线为本地提交 `59f6674`，OpenCDC 0.96.1、Strict CDC 策略 130。最小工程在 q 上声明无参考时钟的 `set_output_delay -max`，并用 `set_false_path -setup -to` 覆盖 q。基线要求端口同时覆盖 setup 和 hold，报告 `CON-PORT-DELAY-NO-REFERENCE`，Strict CDC 返回 5。

策略 131 保留 I/O 延时声明的最小和最大范围，复用输出 CDC 对 setup 和 hold 的映射，按方言核对端口例外的有效覆盖。XDC 可分别约束两类检查。Quartus 会把单一最小或最大延时用于两类检查。针对两种检查的完整例外可以由多条声明共同覆盖。[AMD UG903 输出延时选项](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Use-of-set_output_delay-Command-Options) · [AMD UG835 输入检查](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/check_timing) · [Intel 输入延时](https://www.intel.com/programmable/technical-pdfs/683432.pdf#page=164) · [Intel 输出延时](https://www.intel.com/programmable/technical-pdfs/683432.pdf#page=178)

最小工程返回 0，时钟分析和 CDC 结果逐项一致。输入与输出各自测试最大延时搭配 setup、最小延时搭配 hold。覆盖了错误检查仍会阻断。Quartus 的单独 setup 例外不足以覆盖单一最大值，完整 setup 和 hold 例外则通过。例外按端口位应用，无参考时钟的延时本身不建立时钟域。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0。原板工程器件为 `GW5AST-LV138FPG676AES`。语料复现使用原工程的 DVI TX 网表和已验证的 `cam2dvi_tx` 封装，保留 `cam2dvi_tx-base.sdc` 和 `cam2dvi_tx-derived.sdc`，并追加以下约束。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
set_output_delay -max 1 [get_ports {data_p[0]}]
set_false_path -setup -to [get_ports {data_p[0]}]
```

基线误报 `data_p[0]` 缺少时钟参考或完整端口例外，返回 5。策略 131 验证了适用检查的覆盖，返回 0。两版时钟分析和完整 CDC 结果逐项一致，寄存器跨域和输出跨域均为零。

固定 SystemVerilog 与 VHDL 语料的 109 个原始工程配置完成对比。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 均与策略 130 一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误。本机 CTest 932 项全部通过。

只读挂载 DMG 后，用包内命令行、Cocoa 界面和 HTML 报告复核八个专项场景。TGZ 完整解包后复核 XDC 最大输出延时的 setup 覆盖。两个安装包均核对 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/unreferenced-io-checks-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/unreferenced-io-checks-packages"
```
