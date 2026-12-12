# macOS Verilog 只初始化的存储位

本阶段以提交 `0934255` 为基线，将 Strict CDC 从策略 181 升级至 182。Verilog 静态存储位的初值可来自声明、初始过程或初始化文件。只有初值可以证明且该位没有运行时驱动时，分析器才把它表示为常量驱动。带寄存器、锁存器、连续赋值或子模块驱动的位继续沿现有驱动参与分析。独立初始过程写入不同值时报告 `IR-INITIAL-CONFLICT`，无法分析的延迟过程也会使其可能写入的初值保持未核验。厂商原语近似模型沿用既有处理。 [IEEE 1800-2017 §10.5](https://fpga.mit.edu/6205/_static/F25/documentation/1800-2017.pdf#page=242)

## 复现

最小用例复刻 `in_error` 声明与 `initial` 重复赋 0 的生成 RTL。基线报 `CDC-UNDRIVEN` 并阻断验收，候选在 IR 中提供 0 驱动并通过 Strict CDC。专项回归覆盖部分位未初始化、两个初始过程赋予不同的值、延迟过程可能改写及带初值的普通跨域寄存器，后者仍按实际写入时钟域报告跨域。

## 原始工程

MiSTVGA 固定提交 `6de2899da398524183b22484d996498793a50589`，保留原始 Arria V GX QPF 与 SDC，顶层 `a5gx_mistvga_top`，器件 `5AGXFB3H4F35C4`。Avalon 错误适配器的上游错误字段宽度为 0，生成 RTL 对占位状态位 `in_error` 作静态零初始化。候选消除了三个实例的悬空误报，完整工程的警告由 27 条降至 24 条。329 条跨域路径逐项相同。 [工程许可](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE) · [错误适配器](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/ip/ssram/memory/synthesis/submodules/memory_mm_interconnect_0_avalon_st_adapter_error_adapter_0.sv#L82-L105) · [原始 SDC](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/a5gx_mistvga.sdc)

OV13850 使用同一份 MIG 仿真网表及 XDC，时钟分析、346 条跨域、124 条警告和建议 SDC 与基线一致。 [输入与许可记录](stage-macos-xci-block-memory-width.md)

FMCOMMS2 对照使用 Analog Devices HDL 固定提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f`。其中 20 条告警来自 `ad_addsub` 中只在声明时赋值的常量操作数 `B_reg`，8 条来自未实例化延迟写入过程的 `ad_dds_cordic_pipe` 配置。对应的 28 条悬空告警均消除。 [声明与使用位置](https://github.com/analogdevicesinc/hdl/blob/c9a501d87a420d2e28aa9d931557bdb4122f3c4f/library/common/ad_addsub.v#L66-L84) · [条件生成的延迟过程](https://github.com/analogdevicesinc/hdl/blob/c9a501d87a420d2e28aa9d931557bdb4122f3c4f/library/common/ad_dds_cordic_pipe.v#L91-L100)

109 个现有工程配置的基线对照中，30 个配置的诊断发生变化，`CDC-UNDRIVEN` 由 2001 条降至 1470 条。所有配置的验收结论和建议 SDC 保持一致。

工程对照直接比较 JSON 报告。复核这 30 个配置的现有脚本文本断言时，18 个配置在 macOS 基线已有输出差异。FMCOMMS2、Zybo Sobel 和两种 Microwatt Arty 配置的四条断言随本次输出更新，均已在本机核验。

Microwatt 固定 Arty 配置和 Arty JTAG 配置各从 173 条跨域降至 172 条。生成的 LiteEth RTL 将接收端 `maccore_liteethphymiirx_source_payload_last_be` 初始化为 0，且没有后续写入。该位经接收管线传到 CRC 检查的字节使能，使 CRC 错误脉冲始终为 0，因而接收域的告警触发器保持初值。独立分析原始 LiteEth 实现时，旧版报告 12 条跨域，新版报告 11 条。用旧版把这一位在同一 RTL 中显式接 0 或 1，分别得到 11 或 12 条跨域，验证了消失的是 `core_pulsesynchronizer1_toggle_i` 到 `xilinxmultiregimpl40` 的那条路径。 [接收端初值](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/liteeth/generated/arty/liteeth_core.v#L890-L902) · [CRC 字节使能](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/liteeth/generated/arty/liteeth_core.v#L2046-L2066) · [告警触发器](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/liteeth/generated/arty/liteeth_core.v#L3290-L3295)

## 本地验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。OpenCDC 版本为 0.96.1，Release 构建启用警告即错误。专项 CTest 通过 150 项，完整 CTest 通过 996 项。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/initial-storage-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/initial-storage-packages"
opencdc analyze MiSTVGA/fpga/a5gx/a5gx_mistvga.qpf --require-clean --quiet --json mistvga.json --suggest-sdc mistvga.sdc
opencdc analyze ov13850-netlist.ocdc.json --require-clean --quiet --json ov13850.json --suggest-sdc ov13850.sdc
```

DMG 与 TGZ 均通过 arm64 架构、应用签名、系统 Tcl 链接和 SHA-256 校验。包内原生 Cocoa 应用通过静态值验收并正确报告部分初始化留下的缺口，消息搜索、延迟列表和取消检查均通过。包内 CLI 通过完整 Strict CDC 回归。安装包使用本机 ad-hoc 签名。
