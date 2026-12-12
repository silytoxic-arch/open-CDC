# macOS Vivado 最小延时报告

以本地提交 `98cc7c5` 和 Strict CDC 策略 160 为基线。ADI ADRV9009 KCU105 的 XDC 第 131、132 行在同一个有向时钟对上声明 5 ns 最大延时和 1 ns 最小延时。基线把最小延时计入忽略统计。[ADI 原始 XDC](https://github.com/analogdevicesinc/hdl/blob/c9a501d87a420d2e28aa9d931557bdb4122f3c4f/projects/adrv9009/kcu105/system_constr.xdc#L131-L132)

macOS 支持报告包含 `-from` 或 `-to` 集合的 Vivado XDC 最小延时声明，保留带符号的数值、单位、起止对象和源码位置。JSON 的 `minDelayLimits` 与既有 `maxDelayLimits` 对应，HTML 分别列出最小与最大延时。桌面 Delay limits 表使用同一套按需行模型，最小延时行支持源码跳转。空集合及超出当前模型的边沿或经过点限定保留诊断。建议 SDC 保留新增异步时钟组前的人工复核提示，CDC 判定使用原有时钟和路径证据。实际时序收敛由实现后的时序分析验证。[AMD set_min_delay](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/set_min_delay)

## 验证

使用 ADI HDL 固定提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f`，原始 XDC 标注 ADIBSD，KCU105 目标器件为 `xcku040-ffva1156-2-e`。独立 RTL 顶层 `top` 使用两级同步，定义 8 ns 的 `mmcm_clkout1` 和 12 ns 的 `mmcm_clkout0`，加载逐字保留的原始第 131、132 行。候选分别报告 5 ns 和 1 ns，起止方向一致。两版的 RTL IR 和建议 SDC 逐字节一致，都报告一条已同步跨域，Strict CDC 通过并退出 0。

Fuxi 使用固定提交 `5588a4db18298a8a5ff2c3373446b46047ec7439` 的原始板级配置。仓库许可文件为 GPLv3，顶层为 `SoC`，器件为 `xc7a200tfbg676-2`。闪存 XDC 的 1.500 ns 和 0.100 ns 声明都引用当前 IP 模型未提供的 `SCK_O_reg_reg/C`。现按第 5 行报告最小延时起点未命中，分析警告由 11 增至 12，未命中约束诊断由 6 增至 8。唯一一条 CDC 路径和建议 SDC 一致，Strict CDC 继续阻断并退出 5。macOS 工程回归脚本已核对第 5 行诊断和新的警告数。[Fuxi 原始 XDC](https://github.com/MaxXSoft/Fuxi/blob/5588a4db18298a8a5ff2c3373446b46047ec7439/soc/soc.srcs/constrs_1/new/timing.xdc#L4-L5)

专项覆盖引脚和时钟范围、负值、Tcl 限值、空端点、非法数值、最小延时参与时钟组复核，以及桌面表格中的类型和源码跳转。原生 macOS 的 128 项定向 CTest 和 992 项完整 CTest 均通过。

对照 109 个固定 SystemVerilog 和 VHDL 工程配置。除策略编号和 Fuxi 的诊断及阻断计数外，报告对照一致。全部配置的 CDC 路径、验收判定、退出码和建议 SDC 均一致，两版各报告 2,856 条 `CDC-UNDRIVEN`。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误。应用版本 0.96.1，Strict CDC 策略 161。

原生 Cocoa 验证了 ADI 约束和最小延时专项。DMG 和 TGZ 分别通过签名、arm64 架构、系统 Tcl 链接、延时表及源码导航、Messages 搜索、取消操作和完整 CLI Strict CDC 验收。两个构建包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-min-delay-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-min-delay-packages"
```
