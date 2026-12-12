# 保留已确认的物理时钟查询结果

基线为本地提交 `769bd5b`，OpenCDC 0.96.1、Strict CDC 策略 116。BUFR 工程先用 `get_clocks -of_objects` 保存一个已确认的推导时钟。后来在同一输出引脚创建显式时钟，基线会重新解释原物理查询。用旧查询设置的 false path 和排他分组因此可能漏报输出跨域，读取旧成员的时间属性也可能在建域后使用替换时钟。另一用例中，旧声明仍有效，但查询引脚新增了一个时钟声明，基线仍会把旧查询改绑到新声明。

策略 117 保留已确认物理查询的原始成员，包含已确认的空集合。对显式时钟使用声明身份，对已建模时钟核对名称和物理来源。原引脚被覆盖、旧模型失效或显示名称被复用时，依赖旧成员的约束报告待核验。时钟分组仍会检查可能涉及原物理域的跨域路径。尚未确认的物理查询继续在建域后解析。正例使用新查询选择新时钟，也验证了来自 BUFR 的已确认 40 ns 主时钟可以生成 80 ns 的时钟。替换主时钟后，生成时钟的主时钟和周期均保留未知。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`。顶层为 `a5gx_mistvga_top`，器件为 Arria V `5AGXFB3H4F35C4`。保留原 HDL 和三份 SDC，在临时工程副本末尾加入以下内容。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set endpoint [get_pins -compatibility_mode {u_ssram_pll|altpll_component|auto_generated|generic_pll1~PLL_OUTPUT_COUNTER|divclk}]
set saved [get_clocks -of_objects $endpoint]
if {[llength $saved] == 1} {
    create_clock -name identity_probe -period [get_property PERIOD [lindex $saved 0]]
}
create_clock -name pll_override -period 19 $endpoint
set_output_delay -clock $saved 0 [get_ports {lpci_ad[0]}]
```

探测时钟 `identity_probe` 在两版均记录原 PLL 的 10 ns 周期。基线的输出延时转而绑定 19 ns 的 `pll_override`，新增一条从 `pci_clk` 到该时钟的输出误报。策略 117 在临时约束第 7 行报告失效选择，保留原来的 PCI 输出延时。该误报消失，原有 310 条寄存器路径逐项一致。两版退出码均为 3。

对比固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 均与策略 116 基线一致。两版的 `CDC-UNDRIVEN` 均为 2,856 条。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建，932 项 CTest 全部通过。使用挂载的 DMG 在命令行和原生 Cocoa 界面验证 13 个回归用例。另行完整解压 TGZ，验证签名及 arm64 架构，并在命令行和 Cocoa 界面复核失效查询用例。两份交付包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-physical-clock-identity-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-physical-clock-identity-packages"
```
