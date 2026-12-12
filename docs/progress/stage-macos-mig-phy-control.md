# macOS Xilinx MIG PHY 复位延时

以本地提交 `6591655` 和 Strict CDC 策略 165 为基线。macOS 载入生成的 Verilog 网表时，从内置 `PHY_CONTROL` 接口取得端口方向和位宽。`set_max_delay -datapath_only` 指向具有非常量驱动的 `RESET` 引脚时，CLI JSON、HTML 和桌面时钟页记录起止对象、数值和约束来源，端点类型为 PHY 复位。含常规引脚的混合目标集合保留诊断。PHY 控制器内部依赖、校准及实际时序余量仍需验证。 [Xilinx UNISIM 接口](https://github.com/Xilinx/XilinxUnisimLibrary/blob/master/verilog/src/unisims/PHY_CONTROL.v#L45-L141) · [AMD UG586](https://docs.amd.com/r/en-US/ug586_7Series_MIS/PHY-Control-Block)

## 原始工程

CSI2Rx 固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937`，顶层 `ov13850_demo`，器件 `xc7k325tffg900-2`。使用导出的 Vivado 工程清单，在本地副本中将 MIG 7 系列 4.0 的 `ddr3_if.xci` 替换为同目录的 `ddr3_if_sim_netlist.v`，保留原始板级和 MIG XDC。用户代码和生成文件的许可见上游说明。 [上游许可说明](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/LICENSE.notes) · [原始 MIG XDC](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/examples/ov13850_demo/ov13850_demo.srcs/constrs_1/imports/constraints/ddr3_if.xdc#L437-L450)

```sh
opencdc analyze ov13850-netlist.ocdc.json --blackbox-unknown --require-clean --quiet --json report.json --suggest-sdc suggested.sdc
```

第 447 行的 5 ns 限值命中两个 `PHY_CONTROL/RESET`。网表中的 `.RESET(in0)` 实际接到 `ui_clk_sync_rst`，由约束选中的 `rstdiv0_sync_r1_reg_rep` 经 `LUT1` 驱动。对照中 218 条 CDC 路径的指纹、时钟对和判定一致，其中 12 条已同步。已有 4 条路径例外和 4 条多周期声明仍然匹配，建议 SDC 一致。

两条未命中约束诊断消除，警告由 164 条降至 163 条。两个 `PHY_CONTROL` 实例由通用黑盒诊断转入原语行为核验，Strict CDC 原语行为阻断由 12 项增至 14 项。24 个待核验的 PHASER 时钟继续保留未知周期和主时钟。两版均以退出码 5 阻断。

## 回归

专项 RTL 复现了层次 `current_instance` 内的引脚查找，验证了 5 ns 数值、源位置、原语端点和未获豁免的独立跨域。断开的 PHY 引脚、同名普通端口和混合目标覆盖了拒绝场景。基线未能报告具体的 PHY 原语行为阻断，候选通过专项用例。

174 项专项 CTest 和 992 项完整 CTest 全部通过。

以同一基线和候选对照 109 个固定的 SystemVerilog 和 VHDL 标准工程配置。两版的 CDC 路径、验收判定、退出码、建议 SDC 和比较的报告字段一致，策略编号随版本更新。两版各报告 2,856 条 `CDC-UNDRIVEN`。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误。应用版本为 0.96.1，Strict CDC 策略为 166。

DMG 和 TGZ 分别通过容器完整性、签名、arm64 架构、系统 Tcl 链接、原生 Cocoa 报告与源码导航、完整 CLI Strict CDC 验收和 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-phy-control-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-phy-control-packages"
```
