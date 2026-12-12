# 在同步假定下检查已确认端点例外

基线为本地提交 `c499563`，OpenCDC 0.96.1、Strict CDC 策略 142。最小工程由 `launch` 驱动同一捕获域的 `selected_q` 和 `other_q`。只有到 `selected_q` 的分支经过约束选中的实例引脚。默认 `report` 策略下，基线确认该端点例外并报告两条跨域。使用 `assume_sync` 时，基线在匹配例外之前跳过两条路径，Strict CDC 因策略设置返回 5。

策略 143 在时钟关系未知且可按策略推断同步时，沿实际位依赖核对已确认的端点例外。覆盖 setup 和 hold 的依赖按异步跨域报告，包括由多个约束共同完成的覆盖。最小工程恢复到 `selected_q` 的一条异步跨域，报告注明适用的例外。未选中的同源分支仍按项目策略处理。

专项场景覆盖发射引脚、捕获 D 引脚、有限最大延时、单个位、控制边沿不匹配、仅 setup、配对的 setup 和 hold、两条共同覆盖的实例分支、异步清零引脚、时钟与引脚共同覆盖清零检查、已验证的同步关系。异步清零场景只报告选中的寄存器。组合分支场景保留 CDC-001 违规及联合覆盖说明。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0，板级工程器件为 `GW5AST-LV138FPG676AES`。临时工程使用原始 DVI TX 网表、语料的 `cam2dvi_tx` 封装、`pixel` 输入延时和 Gowin 原语。将语料中的第二份 SDC 替换为以下约束，使物理 `serial` 保持独立且周期未知。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
set_false_path -from [get_clocks pixel] -to [get_pins {tx/serial_data_reg[0]/D}]
```

启用 `assume_sync` 时，基线报告零条路径，策略 143 报告四条到 `serial_data[0]` 的异步跨域。发射寄存器为 `pixel_b`、`pixel_vs`、`pixel_hs` 和该捕获位上的 `pixel_de` 依赖。候选返回 3 并报告四项路径违规。默认 `report` 策略下，两版仍各报告六条路径，涵盖所有捕获位。报告采用 DVI TX 接口模型。

109 个固定 SystemVerilog 和 VHDL 工程配置完成基线对比。诊断、时钟分析、跨域报告、验收结论和建议 SDC 均一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

本机使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 构建启用警告即错误。专项 CLI 测试通过，本机 CTest 共 933 项通过。

只读挂载 DMG 后，通过包内 CLI、Cocoa 界面和 HTML 报告复核 11 个专项场景。完整解包 TGZ 后，通过包内 CLI 和 Cocoa 界面复核实例引脚场景。两包均核对 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/confirmed-endpoint-exception-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/confirmed-endpoint-exception-packages"
```
