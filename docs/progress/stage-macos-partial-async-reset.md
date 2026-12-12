# 保留异步分支对未写入寄存器位的保持条件

基线为本地提交 `f24edca`，OpenCDC 0.96.1、Strict CDC 策略 88。前端会按异步分支的赋值掩码拆分寄存器。对于某个分支未写入的位，基线省略了该分支对普通时钟写入的限制。因此，恒定激活的分支可能留下不可达的数据依赖，动态的分支也可能漏报一个跨域的写入使能。

策略 89 按拆分后的寄存器段保留每个未写分支的非激活条件。它限定已有的时钟使能和同步复位，真实异步复位仍按原事件引脚检查。Verilog 精确比较按 X/Z 的实际匹配结果计算是否允许写入。普通比较遇到无法证实的电平时保留保守追踪。异步分支之间的优先级分析沿用策略 88，本次新增条件用于普通时钟写入。

## macOS 验证

- Verilog 定向用例从 6 条 CDC 路径变成 4 条。封住不可达的数据、同步复位和悬空输入，新增一条动态保持条件进入使能引脚的路径。精确比较未激活的一支仍可写入。同一复位信号驱动另一个寄存器的异步复位时仍单独报告。
- VHDL 定向用例从 2 条路径变成 3 条。补报同样的动态使能，保留原数据与异步复位路径，消除被恒定保持覆盖的悬空输入诊断。
- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，924 项 CTest 全部通过，包含两种 HDL 的定向用例和更新后的 IR 结构断言。
- 对比 109 个固定工程配置，21 个报告有差异。全部严格验收通过与否的结论一致，时钟和建议 SDC 一致，`CDC-UNDRIVEN` 均为 2,856 条。21 个受影响项目的语料检查均通过。另校准 OV13850 和 Nexys A7 OOB 的旧告警预期，基线与候选版本都已有这些约束或未驱动诊断。
- 七个 MiSTer 工程各补报 41 条路径。NES 的逐路径对照确认新增路径都由 `sys_top.reset_req` 从 `FPGA_CLK2_50` 进入 `FPGA_CLK1_50` 的 `pll_hdmi_adj`，其中 37 条经过写使能、4 条经过同步复位，原路径指纹全部保留。MiSTer 和 MiSTVGA 的部分同步链与数据限定分类随可见的使能而变化。例如 `ascal` 的帧结束同步器新增使能后，第二级的连续采样证据不足，路径降为单级检查。
- 三个 BrianHG DDR3 工程各补报 2 条 `RST_IN_c50` 通向 HDMI 配置 I²C 寄存器的使能路径。Chiplab 的五个调试寄存器和 Liron 的 `bitTimer`、`shifter` 补记无发射时钟的复位使能，各新增一个无时钟源。其余差异为 IR 使能和原有无时钟端点的额外连接。
- 以三级同步深度对比 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3，路径数分别为 243、138、7 和 209，路径数据一致。Chiplab 的无时钟源计数从 16 增至 17，其余验收项一致。
- `partial-reset-packages` 下的 DMG 和 tar.gz 均通过 SHA-256 校验，包内 CLI 与 Release 构建字节一致。只读挂载验证应用临时签名，包内 CLI、HTML 及 Cocoa GUI 通过两个定向用例。包内 CLI 复核 Cam2DVI 60 Hz 工程得到 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径，路径描述一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/partial-reset-packages"
```
