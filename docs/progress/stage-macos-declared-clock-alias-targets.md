# 沿导线别名查找时钟声明的所有可用目标

基线为本地提交 `25903b4`，OpenCDC 0.96.1、Strict CDC 策略 134。最小工程保存实例引脚的物理时钟查询，再给两个输入声明同一个时钟 A。被查询的引脚经导线连接到第二个声明目标。这一路没有时钟负载。基线未找到 A，报告分组无匹配，并把 A 到 B 的跨域关系留为未知。Strict CDC 返回 5。

策略 135 复用时钟模型中的导线追踪，从所选引脚停在最近的时钟声明。声明的每个可用目标均可被查询使用，即使尚未触发寄存器时钟追踪。最小工程识别 A 和 B 的互斥分组，返回 0。时钟分组、I/O 参考时钟、时序例外和延迟的周期表达式均使用已核验的目标。选择旁支时不会借用另一分支上的声明，固定电平也不会提供时钟边沿。

九个专项用例覆盖分组、I/O 参考、时序例外、周期表达式、最近的声明、旁支、固定电平、非二值电平以及同一目标上的两个时钟。基线曾从固定和非二值目标建立互斥分组。策略 135 在这两种情况下保留未知关系与跨域，并分别报告无可用时钟和无法核验的分支。时序例外用例虽然正确解析了异步关系，仍会报告未解决的 CDC 违规。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0，原板工程器件为 `GW5AST-LV138FPG676AES`。临时工程保留原工程的 DVI TX 网表、`cam2dvi_tx` 封装及两份 SDC，追加以下约束。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
set unloaded [get_clocks -of_objects [get_pins tx/I_rgb_vs]]
create_clock -name AUX -period 19 [get_ports {hs vs}]
set_clock_groups -asynchronous -group $unloaded -group [get_clocks serial]
```

基线把 `tx/I_rgb_vs` 报为未匹配。策略 135 找到 `vs` 上的 AUX，确认其与 `serial` 的异步分组。两版的 CDC 报告逐项一致，均因该临时约束下的一项排除源返回 5。

109 个固定 SystemVerilog 和 VHDL 工程配置完成对比。诊断、时钟分析、CDC 报告、验收结论和建议 SDC 均与策略 134 一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误。本机 CTest 933 项全部通过。

只读挂载 DMG 后，用包内命令行、Cocoa 界面和 HTML 报告复核九个专项用例。TGZ 完整解包后复核 I/O 参考时钟。两包均核对 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/declared-clock-alias-targets-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/declared-clock-alias-targets-packages"
```
