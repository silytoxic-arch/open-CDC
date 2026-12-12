# 按位匹配输出 false path

基线为本地提交 `9c7dc82`，OpenCDC 0.96.1。两位直通总线上的 `set_false_path -from [get_ports {d[0]}] -to [get_ports q]` 以前会隐藏两个输出位并通过 Strict CDC。旧构建也会将指向 `q_reg/D` 或 `q_reg` 的例外用于同网的顶层输出 `q`，并漏掉由 `get_clocks -of_objects` 指定的输出源时钟。

输出检查现在保留目的端口的类型及位号，将源位解析到网络的实际驱动位。综合依赖区间存在空洞时，复用输出依赖遍历确认实际参与的位。多条 false path 可以共同覆盖一个输出上的不同源位。同网寄存器的例外保留在寄存器路径上。源时钟对象由共享时钟模型解析。 [Vivado 时序例外参考](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/set_false_path) · [Vivado 时钟对象参考](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/get_clocks)

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3，Release CTest **766/766**。覆盖层次直连、稀疏和连续组合依赖、只匹配一个位和匹配整条总线、同名寄存器及输出端口、源时钟对象的正反例。Strict CDC 策略版本为 3。
- 用上一安装包的 CLI 对照 **107 个固定的真实工程配置**。展开、RTL、时钟、CDC、诊断及汇总全部一致。
- 从只读挂载的 DMG 运行原生 Qt 和 CLI。单个位例外保留 `top.q[1]`，Strict CDC 阻断，CLI 退出码为 5。整条总线的例外通过验收。压缩包中的 CLI 对单个位例外给出相同结果。AArch64 架构、本机临时签名、DMG 完整性及两份安装包 SHA-256 校验均通过。
- 从同一 DMG 验证原始 Cam2DVI 工程及两份 Gowin 网表。直接和重新载入导出项目的结果一致，维持 20 个时钟、7,006 个已归域寄存器以及 226 条路径。诊断、展开、时钟、CDC 和验收与上一构建一致。
- 单独检查了四位寄存器驱动的输出。`[get_cells {sent_reg[2]}]` 与 `[get_pins {sent_reg[2]/Q}]` 均只覆盖 `q[2]`，对照中选择整个寄存器可覆盖四个位。

寄存器到寄存器的聚合报告仍存在一个已复现的问题。四位异步总线仅有目的位 2 被选中时，整个聚合路径仍被标记为匹配该例外。对合成用例按 `--timing-exception` 添加豁免后，未覆盖的位也随聚合路径通过 Strict CDC。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/output-false-path-packages"
```
