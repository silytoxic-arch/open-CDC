# 按物理目标核验生成时钟的主时钟

基线为本地提交 `08eefec`，OpenCDC 0.96.1、Strict CDC 策略 135。最小工程把 A 声明在活动输入和一个接固定电平的实例引脚上，再以该引脚的别名为 G 查询主时钟。基线选中 A，为 G 计算 20 ns，CDC 报告省略了 A 到 G 的路径。把固定电平换成 X 也能复现。物理查询既能在声明前保存并延迟解析，也能在声明后执行。

策略 136 按被查询的目标判断是否有时钟证据。固定二值电平不贡献候选。非二值电平保留未解析分支。单独查询活动目标、按名称选择仍有活动目标的 A，以及同时查询一个活动目标和一个固定目标，仍得到 20 ns。查询仅命中固定目标时报告无时钟匹配。选择包含非二值分支时，即使还有活动候选，也会报告该分支。两种失败都保留周期未知的 G，并报告一条关系未知的 A 到 G 跨域。依赖 G 周期的 Tcl 条件报告待核验，基线误应用的互斥分组也不再生效。

九个专项用例覆盖查询发生在声明前后、混合物理目标、有效的名称选择、有效的引脚别名和依赖周期的 Tcl 条件。CLI 用例核对 Strict CDC 退出码、HTML 阻断项、主时钟、周期和跨域。六个无有效主时钟的用例均返回 5，且各保留一条关系未知的跨域。无其他约束警告的活动目标用例返回 0。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`。仓库根许可证为 Apache-2.0，板级工程使用 `GW5AST-LV138FPG676AES`。语料工程以 `cam2dvi_tx` 为顶层，使用原工程的 DVI TX 网表、语料中的封装和两份 SDC，并启用 Gowin 原语。临时项目追加以下约束。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
set stopped [get_clocks -of_objects [get_pins tx/I_rst_n]]
create_clock -name AUX -period 19 [concat [get_ports hs] [get_pins tx/I_rst_n]]
create_generated_clock -name G -master_clock $stopped -divide_by 2 [get_ports de]
```

基线从固定为 1 的 `tx/I_rst_n` 选中 AUX，给 G 赋予 38 ns。策略 136 报告该主时钟查询无匹配，G 的主时钟和周期均留空。AUX 的 19 ns、`pixel` 和 `serial` 的周期及其主从关系均保持原值。该附加约束下，两版均报告零条跨域路径和两个被排除的源，Strict CDC 均返回 5。策略 136 增加一项未匹配约束。

109 个固定 SystemVerilog 和 VHDL 工程配置完成基线对比。诊断、时钟分析、CDC 报告、验收结论和建议 SDC 均一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

本机使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 构建启用警告即错误。专项 CLI 测试通过，原生 CTest 共 933 项通过。

只读挂载 DMG 后，用包内 CLI、Cocoa 界面和 HTML 报告复核九个专项用例。完整解包 TGZ 后，使用包内 CLI 和 Cocoa 界面复核活动目标用例。两包均核对 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/generated-master-unusable-targets-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/generated-master-unusable-targets-packages"
```
