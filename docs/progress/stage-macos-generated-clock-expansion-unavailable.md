# 派生时钟集合保留未确认的成员资格

基线为本地提交 `522e50f`，OpenCDC 0.96.1、Strict CDC 策略 138。最小工程的 A 缺少有效主时钟，B 从 A 派生。基线通过 `get_clocks -include_generated_clocks` 展开并筛选 B，视它为互斥组的确定成员，省略 A 到 B 的跨域。Strict CDC 因未匹配约束返回 5。

策略 139 把依赖不可用主时钟或循环的展开成员留作可能成员。时钟分组保留可能受影响的跨域路径，时序例外继续使用已确认成员。属性筛选可以排除可能成员，同一集合里的显式选择也可以确认成员资格。最小工程现在报告分组位置与待确认的 B，并保留一条关系未知的跨域，出口状态仍为 5。

七个专项场景覆盖缺失主时钟、循环、假定同步、时序例外、同组显式确认、筛选排除和正常的派生关系。缺失或循环导致的不确定分组保留 A 到 B 的路径。正常展开建立互斥关系，Strict CDC 返回 0。显式确认和筛选排除场景都保留已确认的互斥关系，同时继续报告原有的主时钟缺失。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0，板级工程器件为 `GW5AST-LV138FPG676AES`。临时项目继续使用原始 DVI TX 网表、语料的 `cam2dvi_tx` 封装、输入延时和 Gowin 原语。第一行替换基准 SDC 中的 `pixel` 主时钟声明，第二行来自语料的原有派生约束，第三行追加到独立 SDC。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
create_generated_clock -name pixel -master_clock ABSENT -divide_by 5 [get_ports pixel]
create_generated_clock -name serial -source [get_ports pixel] -multiply_by 5 [get_ports serial]
set_clock_groups -logically_exclusive -group [get_clocks -include_generated_clocks pixel -filter {NAME == serial}] -group [get_clocks pixel]
```

基线判定 `pixel` 和 `serial` 互斥，跨域路径为零。策略 139 报告 `serial` 的成员资格待核验，恢复六条从 `pixel` 到 `serial` 的关系未知路径。Strict CDC 均返回 5。报告继续使用 DVI TX 接口模型。

109 个固定 SystemVerilog 和 VHDL 工程配置完成基线对比。诊断、时钟分析、跨域报告、验收结论和建议 SDC 均一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

本机使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 构建启用警告即错误。专项 CLI 测试通过，本机 CTest 共 933 项通过。

只读挂载 DMG 后，通过包内 CLI、Cocoa 界面和 HTML 报告复核七个专项场景。完整解包 TGZ 后，通过包内 CLI 和 Cocoa 界面复核正常派生关系场景。两包均核对 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/generated-clock-expansion-unavailable-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/generated-clock-expansion-unavailable-packages"
```
