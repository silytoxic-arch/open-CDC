# 保留依赖无效主时钟的跨域路径

基线为本地提交 `e9b0bfa`，OpenCDC 0.96.1、Strict CDC 策略 137。最小工程给生成时钟 A 指定不存在的主时钟，再通过 A 的物理端口为 B 指定来源。基线报告约束未匹配，仍将 A 和 B 判为同步，省略 A 到 B 的寄存器跨域。Strict CDC 因未匹配约束返回 5。

策略 138 在计算周期和关系前沿主时钟依赖检查有效性。生成时钟缺少有效主时钟，或依赖的时钟只有固定电平或非二值目标时，这项状态传给后续派生时钟。报告保留寄存器的时钟域和已解析的主时钟引用，并把受影响的时序关系标为未知。最小工程仍返回 5，报告新增一条关系未知的跨域。仅缺少周期的可用物理时钟仍能提供有效的派生关系。

五个专项场景覆盖缺失主时钟、固定电平目标、非二值目标、假定同步以及未指定周期的有效物理主时钟。前四个场景中的 A 到 B 和 B 到 C 跨域均保留为未知。有效物理主时钟用例保留同步关系，周期保持未知，Strict CDC 返回 0。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0，板级工程器件为 `GW5AST-LV138FPG676AES`。临时工程使用原始 DVI TX 网表、语料中的 `cam2dvi_tx` 封装和 Gowin 原语。保留输入延时与 `serial` 派生约束，将 `cam2dvi_tx-base.sdc` 中的 `pixel` 主时钟声明替换为以下第一行。第二行来自语料的 `cam2dvi_tx-derived.sdc`。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
create_generated_clock -name pixel -master_clock ABSENT -divide_by 5 [get_ports pixel]
create_generated_clock -name serial -source [get_ports pixel] -multiply_by 5 [get_ports serial]
```

基线因缺失主时钟返回 5，跨域路径数为零。策略 138 恢复六条从 `pixel` 到 `serial` 的跨域路径，关系均为未知。未匹配约束诊断和退出码 5 得到保留。报告继续使用 DVI TX 接口模型。

109 个固定 SystemVerilog 和 VHDL 工程配置完成基线对比。诊断、时钟分析、跨域报告、验收结论和建议 SDC 均一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

本机使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 构建启用警告即错误。专项 CLI 测试通过，本机 CTest 共 933 项通过。

只读挂载 DMG 后，通过包内 CLI、Cocoa 界面和 HTML 报告复核五个专项场景。完整解包 TGZ 后，通过包内 CLI 和 Cocoa 界面复核未指定周期的有效物理时钟场景。两包均核对 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/generated-master-invalid-ancestry-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/generated-master-invalid-ancestry-packages"
```
