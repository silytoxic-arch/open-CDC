# 在时钟追踪后应用 XDC 时钟筛选

基线为本地提交 `557d4bc`，OpenCDC 0.96.1。旧构建忽略 `get_clocks -filter`。最小工程在同一端口声明普通时钟和参考另一端口的生成时钟，旧构建把二者都作为输出延迟参考，Strict CDC 因时钟不唯一返回 1。

时钟筛选随集合保留，在寄存器时钟追踪、主时钟解析和分频周期计算之后求值。允许通过名称模式、正则或设计对象构建候选集合，嵌套 `get_clocks` 和 Tcl 变量保留筛选。在时钟分组、时钟级和路径级例外以及 I/O 延迟中使用同一解析结果。空集合会产生未匹配诊断，I/O 延迟仍要求唯一参考时钟。未知属性在约束读取阶段报出诊断。 [Vivado get_clocks](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/get_clocks) · [Vivado CLOCK 属性](https://docs.amd.com/r/2023.2-English/ug912-vivado-properties/CLOCK)

属性覆盖 `NAME`、`CLASS`、`MASTER_CLOCK`、`IS_GENERATED`、`IS_USER_GENERATED` 和 `IS_VIRTUAL`。`NAME` 和 `MASTER_CLOCK` 使用时钟模型中的名称。普通候选名称查询和正则候选查询均识别模型别名。状态属性的等值比较校验布尔操作数。`IS_GENERATED` 包含显式生成时钟和有生成器端口或周期描述的已建模输出。`create_generated_clock -master_clock` 在追踪之前要求可用的时钟名称。筛选集合的 `get_property PERIOD` 延迟处理，可传给 I/O 延迟命令。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3，项目告警作为错误。Release CTest **786/786**，覆盖唯一匹配、无匹配、多匹配、未知属性、正则、生成时钟的主时钟、分组和例外作用域。
- CSI2Rx `ov13850_demo.xpr` 使用固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937`。原始 `genesys2.xdc` 两条 HDMI 输出延迟包含嵌套查询，按 `IS_GENERATED && MASTER_CLOCK == clock_p` 筛选 PLL 输出。两条延迟均保留，告警由 10 条降到 8 条。12 个时钟、238 个归域寄存器及完整 CDC 结果一致，包含 66 条跨域路径。既有真实工程检查项通过。
- 和上一安装包逐项对照 **107 个固定真实工程配置**，106 个结果完全一致。唯一差异为 CSI2Rx 的两条筛选告警及其汇总，107 个配置的时钟和 CDC 结果均一致。
- 只读挂载 DMG 后运行 arm64 CLI 与原生 Qt。六组 Strict CDC 结果一致。无匹配的路径例外保留了真实输出跨域。压缩包 CLI 的 JSON 与 DMG 一致，比较时忽略启动时间和运行耗时。另用压缩包复核 OV13850 工程的时钟与 CDC 结果。
- Cam2DVI 原工程和公开 Gowin 网表通过直接分析及导出后重开对照。与上一构建相比，诊断、展开、时钟、CDC 和 Strict CDC 结果一致，包含 20 个时钟、7,006 个归域寄存器和 226 条路径。核验了 DMG 完整性、本地临时签名和两份安装包的 SHA-256。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/clock-filters-packages"
```
