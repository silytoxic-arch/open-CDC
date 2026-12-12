# 按属性筛选 SDC 和 XDC 端口集合

基线为本地提交 `ed599ce`，OpenCDC 0.96.1。旧构建会忽略 `get_ports -filter`，把限定为 `q[1]` 的输出延迟应用到整个总线。它会拒绝 `all_inputs` 和 `all_outputs`，使合法的整组 I/O 延迟缺失。

`get_ports` 现在按 `NAME` 和 `DIRECTION` 筛选，支持比较、逻辑组合、通配符和显式正则。名称筛选使用声明中的总线位索引，`-of_objects` 可继续在已连接的端口位上筛选。输出的路径例外只覆盖筛选出的位。未知属性、缺失操作数和无效正则会使查询返回空集合并报出诊断。带目标的 `create_clock` 匹配为空时保留已存在的时钟，省略目标仍可创建虚拟时钟。 [Vivado get_ports](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/get_ports) · [Vivado PORT 属性](https://docs.amd.com/r/en-US/ug912-vivado-properties/PORT)

`all_inputs` 和 `all_outputs` 包含各自方向的端口以及双向端口。XDC 按当前实例查询，Quartus 按设计的顶层接口查询。XDC 输入延迟会跳过已解析的时钟输入，避免整组端口延迟覆盖其时钟用途。 [Vivado all_inputs](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/all_inputs) · [Vivado all_outputs](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/all_outputs) · [Vivado 输入延迟](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Add-Delay-Input-Delay-Command-Option) · [Quartus 集合命令](https://docs.altera.com/r/docs/683243/25.3/quartus-prime-pro-edition-user-guide-timing-analyzer/collection-commands)

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3，项目告警作为错误。Release CTest **785/785**。筛选延迟只报告 `q[1]`。全输出具有跨域且筛选例外指定 `q[1]` 时，只报告 `q[0]`。使用 SystemVerilog 非打包数组单独复核，选择 `q[5][1]` 只影响对应位。
- 从固定 ADI 提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f` 提取 AD9083 ZCU102 的原始参考时钟和 SYSREF 延迟声明，放入最小 Verilog 接收工程。上一构建把备用输入也归域。当前构建只报告 `sysref_p` 和 `sysref_n` 的跨域，并将备用输入保留为未归域。
- 对照上一安装包分析了 **107 个固定工程配置**，105 个结果一致，全部 CDC 结果一致。ArtyS7-RPU-SoC 的端口筛选已支持，告警由三条减至两条。DE2-115 的四个缺失端口目标停止生成虚拟时钟，分别在原有时钟分组中报告未匹配，仍有 612 个归域寄存器和 16 条跨域路径。两项语料预期已按本机结果复核。
- 只读挂载 DMG 后运行 arm64 CLI 和原生 Qt。五组 Strict CDC 结果一致，包括空目标保留原来的 10 ns 时钟、合法集合通过、无效属性只报阻断及精确的总线位。压缩包 CLI 的报告与 DMG 一致，比较时忽略启动时间和运行耗时。
- Cam2DVI 的原工程和 Gowin 网表通过直接分析和导出后重开对照。与上一构建相比，诊断、展开、时钟、CDC 和 Strict CDC 结果一致，包含 20 个时钟、7,006 个归域寄存器和 226 条路径。已核验 DMG 完整性、本地临时签名及两份安装包的 SHA-256。

当前端口属性覆盖 `NAME` 和 `DIRECTION`。`get_clocks -filter` 仍会提示筛选未受支持，并沿用原有时钟对象查询。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/port-collections-packages"
```
