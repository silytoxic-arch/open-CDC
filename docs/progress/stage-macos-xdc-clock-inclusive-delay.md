# macOS 报告含时钟偏斜的最大延时

以本地提交 `f60c76c` 和 Strict CDC 策略 159 为基线。Microwatt Arty A7 的 XDC 第 639 行在异步复位同步器两级之间声明 2 ns 最大延时。基线将此命令计入忽略统计，报告里缺少限值和引脚。[原始 XDC](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/fpga/arty_a7.xdc#L639)

macOS 现在为支持的 Vivado XDC `set_max_delay` 声明显示范围、端点、数值和源码位置。JSON 使用现有 `maxDelayLimits`，并以可选的 `mode: "clock-inclusive"` 标识这类声明。HTML 与桌面的 Max-delay limits 也显示模式。该模式保留 Vivado 的 hold 检查语义，OpenCDC 继续用原有时钟证据和 CDC 规则评估跨域。建议 SDC 会保留添加异步时钟组前的人工复核提示。报告展示设计声明的限值，实际时序收敛需要实现后的时序分析。[AMD set_max_delay](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/set_max_delay)

## 验证

使用固定上游提交 `f341bed306a9a7281bf65200df8cc1f0a002617d`。Microwatt 核心许可文件标注 CC BY 4.0，Arty A7-35 目标器件为 `xc7a35ticsg324-1L`。独立复现使用原始 LiteEth RTL 的顶层 `liteeth_core`，保留原始 XDC 第 635 至 639 行，另行声明 10 ns 的系统时钟和两个 40 ns 的 MII 时钟。

候选报告第 639 行的 2 ns 限值，发射端为 `FDPE/C`、`FDPE_2/C`，捕获端为 `FDPE_1/D`、`FDPE_3/D`。两版的 RTL IR 和建议 SDC 逐字节一致，12 条 CDC 路径和全部 Strict CDC 阻断项相同，CLI 均退出 5。

专项验证了引脚范围的 2 ns 字面限值、时钟范围的 13 ns Tcl 限值、JSON 和 HTML 模式，以及空引脚集合触发未命中阻断。专项中的未知时钟跨域及建议 SDC 的人工复核提示均保留。Qt 表格专项验证模式文本、工具提示和源码跳转。原生 macOS 的 130 项定向 CTest 和 992 项完整 CTest 均通过。

对照 109 个固定 SystemVerilog 和 VHDL 工程配置。Microwatt Arty A7 的 `fixed` 和 `jtag` 各新增一条 2 ns 报告记录，Digilent 同步器示例新增八条 50 ns 记录。差异限于最大延时列表、忽略命令诊断及对应摘要。109 个配置的 CDC 路径、Strict CDC 判定、退出码、时钟关系和建议 SDC 均一致，两版各报告 2,856 条 `CDC-UNDRIVEN`。

原生取消测试在两次完成的分析跨越整秒时会以第一次分析的时间戳检查新结果。修正后，测试以最近一次发布的结果对象和时间戳核对界面提示，连续 60 次通过。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误。应用版本 0.96.1，Strict CDC 策略 160。

原生 Cocoa 验证了 LiteEth 工程、CLI 专项、最大延时表和取消操作。DMG 和 TGZ 分别通过应用签名、arm64 架构、系统 Tcl 链接、Cocoa 最大延时表及取消测试、Messages 搜索和完整 CLI Strict CDC 验收。两个构建包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure -R '^gui\.cancellation$' --repeat until-fail:60
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-clock-inclusive-delay-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-clock-inclusive-delay-packages"
```
