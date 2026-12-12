# macOS MIG DDR3 I/O FIFO 时钟域

以本地提交 `1cb6a01` 和 Strict CDC 策略 169 为基线。macOS 的 `IN_FIFO` 和 `OUT_FIFO` 模型识别实际读写引脚及有效数据位。读数据和空标志属于 `RDCLK`，写数据和满标志属于 `WRCLK`。支持输入端 4×8、输出端 8×4 和两端的 4×4 配置。4×4 模式中的 D5、D6 和 Q5、Q6 保留各自高半字节的附加通道。模型保留外部数据和控制采样关系，对队列内容、内部跨域协议、实际延时和复位释放继续产生原语核验项。 [AMD UG471 I/O FIFO 引脚与时序](https://docs.amd.com/api/khub/documents/IbGcnPFe6eF19RHma_Y~IA/content#page=177) · [AMD UG953 的 `IN_FIFO`](https://docs.amd.com/r/en-US/ug953-vivado-7series-libraries/IN_FIFO) · [Xilinx UNISIM `OUT_FIFO` 参数](https://github.com/Xilinx/XilinxUnisimLibrary/blob/master/verilog/src/unisims/OUT_FIFO.v#L77-L124)

## 原始工程

CSI2Rx 固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937`，顶层 `ov13850_demo`，器件 `xc7k325tffg900-2`。使用导出的 Vivado 工程清单，在本地将 MIG 7 系列 4.0 的 `ddr3_if.xci` 换成 `ddr3_if_sim_netlist.v`，保留板级和 MIG XDC。网表有四个 4×8 `IN_FIFO`、四个 8×4 `OUT_FIFO` 和四个 4×4 `OUT_FIFO`，均采用独立读写时钟。读通道由 PHASER 分频时钟写入，由系统侧时钟读取。写通道由系统侧时钟写入，由 PHASER 分频时钟读取。 [上游许可说明](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/LICENSE.notes) · [原始 MIG XDC](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/vhdl_rx/examples/ov13850_demo/ov13850_demo.srcs/constrs_1/imports/constraints/ddr3_if.xdc)

```sh
opencdc analyze ov13850-netlist.ocdc.json --blackbox-unknown --require-clean --quiet --json report.json --suggest-sdc suggested.sdc
```

12 个 FIFO 的 84 个端口寄存器均解析到实际读写时钟。此前从 `OUT_FIFO/FULL` 延伸至使用端的 336 条无源域连接不再被排除。原有 346 条 CDC 路径的指纹、时钟对和判定一致，其中 12 条已同步。三条最大延时、四条多周期声明和路径例外保持一致。建议 SDC 只因建域顺序改变而重排已有的 PHASER 核验注释，全部语句与核验内容保持一致。

| 对照项 | 策略 169 | 策略 170 |
|---|---:|---:|
| 已解析时钟的 FIFO 端口寄存器 | 0 | 84 |
| 无源域的 FIFO 连接记录 | 336 | 0 |
| 无源域阻断项计数 | 92 | 62 |
| CDC 路径 | 346 | 346 |
| 未知模块诊断 | 14 | 2 |
| 需要核验的原语接口诊断 | 82 | 94 |

两版均以退出码 5 阻断。剩余两个未知模块均为 `PHASER_REF`，原有 28 个 PHASER 时钟核验项仍然保留。

## 回归

CLI 专项用例分别覆盖独立读写时钟、两种数据宽度、4×4 附加位、未使用位和不支持的配置。用例核对写数据和读使能的捕获域，及读数据、空标志和满标志的发射域。使用错误的一侧时钟时，路径仍进入待复核。

172 项专项 CTest 和 992 项完整 CTest 全部通过。

109 个固定的 SystemVerilog 和 VHDL 标准工程配置的 CDC 路径、验收判定、退出码、建议 SDC 和比较的报告字段一致，策略编号随版本更新。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误。应用版本 0.96.1，Strict CDC 策略 170。

DMG 和 TGZ 均通过包完整性、签名、arm64 架构、系统 Tcl 链接、Cocoa 报告与诊断定位、完整 CLI Strict CDC 验收和 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-mig-io-fifo-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-mig-io-fifo-packages"
```
