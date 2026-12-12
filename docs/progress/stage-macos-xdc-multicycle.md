# macOS Vivado 多周期路径声明

以本地提交 `62caffa` 和 Strict CDC 策略 162 为基线。macOS 读取 XDC 的 `set_multicycle_path`，在 JSON 和 HTML 中显示周期倍数、setup 或 hold、参考时钟、沿选择、按顺序执行的端点查询、实例范围和约束位置。桌面报告汇总端点匹配状态，导出 HTML 可查看每条声明。setup 默认参考捕获时钟，hold 默认参考发射时钟，显式 `-start` 和 `-end` 覆盖默认选择。[AMD UG903](https://docs.amd.com/r/2023.2-English/ug903-vivado-using-constraints/set_multicycle_path-Syntax) · [AMD UG835](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/set_multicycle_path)

普通端点列表可使用 Vivado 对象集合或直接使用时钟名称。实例引脚、端口、单元和通过点按选择器的适用对象类型记录。时钟选择在建域后核对实际成员，未解析和过期集合进入严格验收诊断。声明保留 CDC 的现有分域和路径检查。含 `-reset_path` 的声明需要复核例外优先级。建议 SDC 将新增时钟组留待复核，避免覆盖已有的多周期时序要求。实际 setup 和 hold 边沿、时序余量及实现后收敛继续由 Vivado STA 验证。

## 原始工程

Fuxi 固定提交 `5588a4db18298a8a5ff2c3373446b46047ec7439`，许可 GPLv3，顶层 `SoC`，器件 `xc7a200tfbg676-2`。保留原始板级 `soc.bd`、`io.xdc`、`timing.xdc`、LCD IP 仓库及黑盒选项。配置闪存控制器为 Artix-7 AXI Quad SPI v3.2，参数 `C_USE_STARTUP=1`、`Async_Clk=1`、`C_TYPE_OF_AXI4_INTERFACE=1`。原始 XDC 中的 `get_clocks -of_objects` 匹配到 SPI 接口上游的 `SoC.soc_inst.clk_gen.oc_mmcm.CLKOUT3`。[Fuxi 原始 XDC](https://github.com/MaxXSoft/Fuxi/blob/5588a4db18298a8a5ff2c3373446b46047ec7439/soc/soc.srcs/constrs_1/new/timing.xdc#L9-L17)

| 行 | 发射时钟 | 捕获时钟 | 检查 | 倍数 | 参考时钟 |
|---|---|---|---|---|---|
| 11 | clk_sck | CLKOUT3 | setup | 2 | end |
| 12 | clk_sck | CLKOUT3 | hold | 1 | end |
| 16 | CLKOUT3 | clk_sck | setup | 2 | start |
| 17 | CLKOUT3 | clk_sck | hold | 1 | start |

Fuxi 的四条声明均匹配两个时钟。与基线相比，候选仍有 9 个时钟、1,134 个已解析寄存器和 1 条已同步跨域。分析警告保持 10 条，原有 Strict CDC 阻断项一致，退出码仍为 5。建议 SDC 逐字节一致。

## 回归

专项用例核对默认与显式参考时钟、上升和下降沿限定、通过点顺序、物理端点、实例范围、部分未命中的时钟集合、无效倍数及 `-reset_path`。基线仍为专项用例建议异步组。候选保留该用例的未知跨域并提示时序复核。123 项专项 CTest 和 992 项完整 CTest 全部通过。 原始 Fuxi 工程也通过了原生 Cocoa 报告验收，核对多周期摘要、HTML 导出及原有阻断项。


对照 109 个固定的 SystemVerilog 和 VHDL 工程配置。所有配置的 CDC 路径、Strict CDC 判定和退出码一致，两版各报告 2,856 条 `CDC-UNDRIVEN`。Fuxi 增加四条已匹配的声明，`CSI2Rx` 的 OV13850 工程暴露四条此前跳过的 MIG 多周期声明。后者仍有 66 条跨域，警告从 10 条增至 20 条，未命中约束诊断从 13 条增至 23 条，建议 SDC 将原先的一条异步时钟组候选留待人工复核。其余配置的建议 SDC 一致。

OV13850 复核使用 CSI2Rx 固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937`、顶层 `ov13850_demo`、器件 `xc7k325tffg900-2` 和原始 Vivado 工程，使用 MIG 7 系列 4.0 与导入的 DDR3 约束。用户源代码使用 MIT 许可，工具生成的 Xilinx 文件遵循上游单独说明。新诊断指向原始约束第 437、439、443、444 行引用的 MIG 内部选择器。分析继续保留现有 MIG 接口模型。[CSI2Rx 许可说明](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/LICENSE.notes) · [原始 MIG 约束](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/examples/ov13850_demo/ov13850_demo.srcs/constrs_1/imports/constraints/ddr3_if.xdc#L437-L444)

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误。应用版本 0.96.1，Strict CDC 策略 163。

DMG 和 TGZ 均通过签名、arm64 架构、系统 Tcl 链接、原生 Cocoa 报告摘要和 HTML 导出、Messages 搜索、取消操作和完整 CLI Strict CDC 验收。DMG 镜像完整性检查和两个构建包的 SHA-256 校验均通过。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-multicycle-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-multicycle-packages"
```
