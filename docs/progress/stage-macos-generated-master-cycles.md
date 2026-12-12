# 检测生成时钟的主时钟依赖循环

基线为本地提交 `51de4b8`，OpenCDC 0.96.1、Strict CDC 策略 136。最小工程中的生成时钟 A 和 B 互相引用。基线没有算出周期，却把两者判为同步，省略了 A 到 B 的寄存器跨域，Strict CDC 返回 0。

策略 137 在计算时钟周期和关系前检查主时钟依赖图。每个独立循环报告一条 `CON-GENERATED-CYCLE` 错误，并列出每条循环引用及其来源位置。循环内的主时钟链接从分析模型中解除，时钟域和寄存器归属得到保留。循环内及依赖循环的时钟无法提供周期或波形。最小工程现在报告一条关系未知的 A 到 B 跨域，Strict CDC 返回 1。

五个专项用例覆盖正常的前向引用、双节点循环、循环下游、自引用、同一工程中的两个独立循环，以及假定同步策略。循环分支上的两条跨域在假定同步策略下仍可见。独立的有效时钟仍从 7 ns 的虚拟主时钟得到 14 ns 周期。正常的三级时钟依赖得到 10、20 和 40 ns，并通过严格验收。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0，板级工程器件为 `GW5AST-LV138FPG676AES`。使用原工程的 DVI TX 网表、语料中的 `cam2dvi_tx` 封装及 Gowin 原语。复制语料的 `cam2dvi_tx-base.sdc`，保留输入延时，只将 13.468 ns 的 `pixel` 主时钟声明替换为第一行。第二行来自语料原有的 `cam2dvi_tx-derived.sdc`。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
create_generated_clock -name pixel -master_clock serial -divide_by 5 [get_ports pixel]
create_generated_clock -name serial -source [get_ports pixel] -multiply_by 5 [get_ports serial]
```

基线误判 `pixel` 和 `serial` 同步，跨域路径为零，Strict CDC 返回 0。策略 137 将六条从 `pixel` 到 `serial` 的路径报告为关系未知，定位两份约束中的循环引用，Strict CDC 返回 1。报告仍采用 DVI TX 接口模型。

109 个固定 SystemVerilog 和 VHDL 工程配置完成基线对比。诊断、时钟分析、跨域报告、验收结论和建议 SDC 均一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

本机使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 构建启用警告即错误。专项 CLI 测试通过，本机 CTest 共 933 项通过。

只读挂载 DMG 后，通过包内 CLI、Cocoa 界面和 HTML 报告复核五个专项用例。完整解包 TGZ 后，通过包内 CLI 和 Cocoa 界面复核正常的前向引用用例。两包均核对 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/generated-master-cycles-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/generated-master-cycles-packages"
```
