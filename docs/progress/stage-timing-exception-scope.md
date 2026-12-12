# 保留 SDC 时序例外的作用范围

基线是本地提交 `5a7d000`，OpenCDC 0.96.1。最小工程中，`clk_a` 驱动输出，接收端按独立的 `clk_b` 采样。旧构建把带 `-th`、`-setup`、`-rise`、`-fall` 和 `-reset_path` 的 false path 当作覆盖整个输出的例外，报告零条输出跨域并通过 Strict CDC。

时序例外的检查和求值共用选项定义及唯一缩写规则。单独的建立或保持检查、边沿限定、中间节点和例外重置均需要比当前端点模型更具体的语义。遇到这些限定时，分析器跳过整条命令，保留命令及位置诊断，并继续检查 CDC。无额外限定的 false path 以及同时指定 `-setup -hold` 的 false path 延用原有端点匹配规则。 [Vivado Tcl 参考](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/set_false_path) · [Quartus SDC 参考](https://docs.altera.com/r/docs/683432/26.1/quartus-prime-pro-edition-user-guide/set_false_path-quartus-sdc?contentId=FwYDyjdoAMAtneXvulJElQ)

Strict CDC 策略 3 的 `ignored-constraint-options` 阻断项读取 `CON-UNSUPPORTED-OPTION`，包括 `-quiet` 降为提示的诊断。诊断也记录在 JSON 和 HTML 中。

## 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3，Release CTest **763/763**。回归覆盖时钟级和路径级例外、唯一和歧义缩写、`-quiet` 提示及完整的建立与保持检查。
- 用上一安装包的 CLI 对照 **107 个固定的真实工程配置**。展开、RTL、时钟结果和 CDC 完全一致。8 个配置增加 31 条限定条件诊断及相应的诊断汇总计数。Quartus DE2-115 增加 `-rise_to` 或 `-fall_to` 诊断，其余 7 个配置增加 `-through` 诊断。
- 从只读挂载的 DMG 运行 macOS 原生 Qt 和 CLI。六个带限定的最小工程均保留一条异步输出跨域，CLI 退出码为 5。完整的 false path 对照工程通过验收。应用使用本机临时签名，签名与安装包 SHA-256 校验均通过。
- 使用原始 Gowin 工程、约束和两份综合网表验证 Cam2DVI。直接分析与导出后分析一致，20 个时钟、7,006 个归域寄存器和 226 条路径。诊断、展开、时钟、CDC 及验收与上一构建一致。

另有一项已复现的输出端点精度问题。两位直通总线设置 `set_false_path -from [get_ports {din[0]}] -to [get_ports q]` 后，分析器按整条源网络匹配，仍会连同 `q[1]` 一起隐藏。本次构建仍有此限制。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/exception-scope-packages"
```
