# macOS Vivado 配置时钟延时

以本地提交 `2f79c1e` 和 Strict CDC 策略 161 为基线。AMD PG153 给出的 AXI Quad SPI 示例通过 `SCK_O_reg_reg/C` 选择 SPI 时钟发射寄存器，通过 `USRCCLKO` 选择 7 系列配置时钟输入。Fuxi 的原始 XDC 第 4、5 行使用相同的选择器和限值。[AMD PG153](https://docs.amd.com/r/en-US/pg153-axi-quad-spi/Constraining-the-IP) · [Fuxi 原始 XDC](https://github.com/MaxXSoft/Fuxi/blob/5588a4db18298a8a5ff2c3373446b46047ec7439/soc/soc.srcs/constrs_1/new/timing.xdc#L4-L5)

macOS 将该 Vivado 名称作为 AXI Quad SPI v3.2 的 STARTUPE2 模型中现有 `oc_sck` 寄存器的别名。范围由 XCI 配置限定，寄存器身份和时钟域保留原有定义。以实际原语 `STARTUPE2/USRCCLKO` 为目的端的 datapath-only 最大延时进入报告，JSON 将它标记为 `endpointType: configuration-clock`，桌面与 HTML 延时表显示配置时钟标签。混合配置时钟和普通端点的最大延时保留待核验诊断。建议 SDC 在提供新的异步时钟组之前提示人工审阅。限值表示约束声明，实际时序余量仍由实现后的 STA 核验。

## 验证

Fuxi 使用固定提交 `5588a4db18298a8a5ff2c3373446b46047ec7439`，许可 GPLv3，顶层 `SoC`，器件 `xc7a200tfbg676-2`。使用板级 `soc.bd`、原始 `io.xdc` 和 `timing.xdc`，并保留 LCD IP 仓库及黑盒导入选项。`cfg_flash_controller` 使用 Artix-7 AXI Quad SPI v3.2，`C_USE_STARTUP=1`、`Async_Clk=1`、`C_TYPE_OF_AXI4_INTERFACE=1`。另一组 SPI 控制器的 `C_USE_STARTUP=0`。

| 原始约束 | 策略 161 | 策略 162 |
|---|---|---|
| 第 4 行最大延时 1.500 ns | 起点未命中 | 两端匹配，报告配置时钟最大延时 |
| 第 5 行最小延时 0.100 ns | 起点未命中 | 两端匹配，报告最小延时 |

候选继续报告 9 个时钟，1,134 个寄存器全部有域，`clk_sck` 为 100 ns。基线和候选均报告同一条已同步跨域，建议 SDC 逐字节一致。警告从 12 条降至 10 条，未命中约束诊断从 8 条降至 4 条。两版均以退出码 5 阻断验收，保留板级端口方向、未驱动依赖、跳过来源和未建模 RTL 的阻断项。

专项用例核对发射引脚、限值、源码跳转、空起点、普通模块同名引脚，以及包含普通寄存器端点的混合集合。有效声明保留对新增异步时钟组的人工审阅提示。用例中的独立跨域仍为未知关系。基线缺少配置时钟最大延时记录，候选通过该用例。原生 macOS 的 122 项专项 CTest 和 992 项完整 CTest 全部通过。原始 Fuxi 工程的 Cocoa 验收也核对了两条延时、源码跳转和阻断计数。

对照 109 个固定的 SystemVerilog 和 VHDL 工程配置。除策略版本外，只有 Fuxi 的延时记录、诊断、摘要和阻断计数发生变化。全部配置的 CDC 路径、验收判定、退出码和建议 SDC 一致。两版各报告 2,856 条 `CDC-UNDRIVEN`。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误。应用版本 0.96.1，Strict CDC 策略 162。

DMG 和 TGZ 分别通过签名校验、arm64 架构、系统 Tcl 链接、原生 Cocoa 延时表和源码导航、Messages 搜索、取消操作和完整 CLI Strict CDC 验收。DMG 镜像完整性检查和两个构建包的 SHA-256 校验均通过。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-startup-delay-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-startup-delay-packages"
```
