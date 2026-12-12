# macOS 寄存器时钟周期核验

以本地提交 `6a05c9e` 和 Strict CDC 策略 237 为基线。普通单边沿寄存器每个采样周期最多改变一次状态，输出的两个上升沿之间至少经过一个下降沿和下一次上升沿。如果采样周期已验证，声明在该寄存器输出上的时钟应至少为采样周期的两倍。策略 238 对更短的声明报告 `CON-REGISTER-CLOCK-PERIOD`，显示源寄存器、采样时钟、周期下界和约束行，保留原申报周期供核验。检查会去重指向同一寄存器位的别名，并应用于一条声明的所有可用目标。

检查适用于具有单一已验证采样时钟的普通单边沿寄存器。异步控制、门控或复用输入、采样周期未知的情况，以及厂商 IP 模型由各自现有检查处理。这个下界用于说明声明与同步模型的冲突，不能据此得到具体分频比或相位。AMD 将设计内部引脚上的主时钟声明用作时序计算的起点。[Vivado UG903 主时钟说明](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Primary-Clocks)

## ADI CN0506 ZedBoard 原始输入

上游固定提交为 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f`，器件 `xc7z020clg484-1`。约束和块设计 Tcl 标明 ADIBSD，相关 Verilog 文件头提供 GPLv2 或 ADIBSD 授权选项。保留原始 `system_constr.tcl`、`util_mii_to_rmii.v`、`mac_phy_link.v`、`phy_mac_link.v`。使用 `system_top_rmii.v` 的端口定义和 `system_bd.tcl` 的双路连接、`INTF_CFG=1`、`RATE_10_100=0` 重建转换器的封装层级。测试采样寄存器分别接到四个输出时钟，以核对声明、端点及跨域关系。验证范围为开放 RTL 和重建封装，整板 Vivado 生成网表仍待核验。[ADI CN0506 文档](https://developer.analog.com/docs/hdl/latest/projects/cn0506/index.html) · [原始 RMII 约束](https://github.com/analogdevicesinc/hdl/blob/c9a501d87a420d2e28aa9d931557bdb4122f3c4f/projects/cn0506/zed/system_constr.tcl#L145)

Icarus Verilog 13.0 对两个 20 ns 参考时钟分别施加不同初相位。同步复位释放后，四个内部 RX/TX 时钟各记录 14 个上升沿，相邻间隔均为 40 ns。原始约束第 170 至 173 行将四个寄存器引脚的周期声明为 20 ns。基线在重建层级中已解析全部六个时钟，未报告周期差异。新版在上述四行各报告一条周期告警，四个测试跨域路径仍然可见。将四条声明在本地对照副本中设为 40 ns 后，周期告警消失，跨域审查仍然保留。

| 缩减用例 | 基线 Strict CDC 退出码 | 新版退出码 | 周期告警 |
|---|---:|---:|---:|
| 20 ns 采样时钟，声明寄存器输出为 20 ns | 0 | 5 | 1 |
| 20 ns 采样时钟，声明寄存器输出为 40 ns | 0 | 0 | 0 |
| 20 ns 采样时钟，声明寄存器输出为 80 ns | 0 | 0 | 0 |
| 原始双路 RMII 约束及开放 RTL | 5 | 5 | 4 |
| 双路 RMII 的 40 ns 对照副本 | 5 | 5 | 0 |

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
iverilog -g2012 -s period_tb -o period.vvp period_tb.v fixture.v util_mii_to_rmii.v mac_phy_link.v phy_mac_link.v
vvp period.vvp
cmake --build build --config Release --parallel 5
build/bin/opencdc_tests '[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向时钟回归通过 46 个用例及 668 条断言。完整 CTest 通过 1,039 项，用时 32.85 秒。CLI 回归继续检查合成波形的原有边沿计算，周期违反下界的用例同时检查 Strict CDC 阻断。将只用于验证查表选择行为的寄存器别名用例设为符合下界的 26 ns。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置和 Cam2DVI 整板网表。排除运行时间和验收策略版本后，110 项的 CLI 退出码、完整 JSON、诊断顺序和建议 SDC 都与基线一致。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，包内 CLI、JSON、HTML 和 Cocoa 桌面应用通过表中的五个定向用例，并通过 200 时钟 JSON 对照、800 时钟矩阵和后台报表导出。镜像完整性、应用签名及 SHA-256 校验通过。主程序均为 arm64，最低部署目标为 macOS 15.0。

DMG 的 SHA-256 为 `f7ebdc3b56612de6781ab3e2a7154f9b6a76902f2c0761254ad2a4537c8b7b3d`。
