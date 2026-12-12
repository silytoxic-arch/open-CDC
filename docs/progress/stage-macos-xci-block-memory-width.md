# macOS Vivado 原生块内存位宽与端口

基线为本地提交 `44343eb` 和 Strict CDC 策略 172。本阶段升级至策略 173。原生 Block Memory Generator 按有写权限的端口建立存储依赖。单端口 RAM 和简单双口 RAM 只使用 A 口写源，真双口 RAM 保留两侧写时钟。读宽按小端顺序拼接或选择对应分段，支持最高 32:1 的二次幂位宽比例。同一端口读写宽度不同时，较宽的访问按器件规则忽略相应低位地址。无效比例会生成覆盖缺口诊断。 [AMD PG058 v8.3 接口和位宽规则](https://docs.amd.com/api/khub/documents/Uso4QLBXXtlx2fgym9Z7Vw/content#page=48)

高位行地址折叠到有界存储索引，数据分段地址独立保留。动态地址经过 CDC 图时，报告可能保留整组存储位的依赖范围。物理地址碰撞、内存内容、冲突写入和逐字节写掩码属于独立核验范围。

## 原始工程

CSI2Rx 固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937`，顶层 `ov13850_demo`，器件 `xc7k325tffg900-2`。使用 Vivado 导出的工程清单，将 MIG 配置替换为上游自带的 `ddr3_if_sim_netlist.v`，保留原始板级和 MIG XDC。两份 `blk_mem_gen` 8.3 原始 XCI 均为 `Simple_Dual_Port_RAM`，输入帧缓冲的 A 口为 4096×64、B 口为 1024×256，输出帧缓冲方向相反。两份配置均提供各自的 `clka` 和 `clkb`。 [上游许可说明](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/LICENSE.notes) · [输入帧缓冲 XCI](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/examples/ov13850_demo/ov13850_demo.srcs/sources_1/ip/input_line_buffer_1/input_line_buffer.xci) · [输出帧缓冲 XCI](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/examples/ov13850_demo/ov13850_demo.srcs/sources_1/ip/output_line_buffer_1/output_line_buffer.xci)

```sh
opencdc analyze ov13850-netlist.ocdc.json --require-clean --quiet --json report.json --suggest-sdc suggested.sdc
```

两条 `oc_mem_b{0}` 未驱动告警均消除，警告总数由 126 降至 124。346 条 CDC 路径的时钟关系、状态、指纹和时序例外一致，时钟报告和建议 SDC 一致。帧缓冲两侧时钟在原约束下都从 `clock_p` 派生。两版仍因 96 项原语行为核验、320 条未知时钟关系跨域等项以退出码 5 阻断。

## 回归

同域 CLI 用例在基线触发一条 `undriven-dependencies` 并退出 5，候选通过严格验收。独立时钟用例验证两个宽度转换方向、读取高位地址产生的跨域依赖、真双口两侧写时钟，以及无效的 3:1 位宽比例。

163 项专项 CTest 和 994 项完整 CTest 全部通过。

109 个固定 SystemVerilog 和 VHDL 工程配置的路径判定、退出码和建议 SDC 一致。七个工程的内部寄存器或网表统计随模型更新。四个工程共消除 26 条 `oc_mem_b` 未驱动告警，Chiplab 22 条、OV13850 两条，Fuxi SoC 和 USB2Device 各一条。语料合计由 2,856 条降至 2,830 条。Chiplab 与 USB2Device 的既有路径只更新模型内的路径预览和源位置。ArtyS7 与 USB2Device 各有一个跳过连接的模型源码位置更新。

Icarus Verilog 13.0 运行两份原始 XCI 生成的 HDL。基线在第一个读操作输出未知值。候选以独立读写时钟事件在第 4 行和第 260 行验证了两个转换方向的四个分段。

```sh
iverilog -g2012 -s testbench -o candidate-lanes.vvp candidate-input_line_buffer.v candidate-output_line_buffer.v lanes_tb.sv
vvp candidate-lanes.vvp
```

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误，应用版本为 0.96.1。

DMG 和 TGZ 均通过包完整性、签名、arm64 架构、系统 Tcl 链接、原生 Cocoa 验收和完整 CLI Strict CDC 回归。两个包的 SHA-256 校验通过。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xci-block-memory-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xci-block-memory-packages"
```
