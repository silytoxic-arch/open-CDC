# 校验端口延迟参数和参考时钟

基线为本地提交 `d94b93d`，OpenCDC 0.96.1。缺少延迟值、给出两个延迟值或使用非有限值时，旧构建仍可能给输入归域。在最小工程中，用端口对象代替时钟、给出多个时钟对象或给出匹配多个时钟的通配符也会使 Strict CDC 通过。使用 `get_ports -quiet` 返回空集合的输出约束会静默省略输出检查。

两个 I/O 延迟命令现在明确校验完整语法、一个有限延迟值和一个端口列表，随后在时钟追踪后要求唯一的参考时钟。时钟集合通过名称、别名、模式或设计对象解析。Tcl 负数、科学计数法和带有效来源的时钟周期延迟表达式仍可使用。空端口集合会进入 Strict CDC 既有的未匹配约束阻断项。`-reference_pin` 需要引脚相对时钟模型，其约束会以不支持选项记录。 [Vivado 输入延迟](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/set_input_delay) · [Vivado 输出延迟](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/set_output_delay) · [Quartus I/O 时序](https://docs.altera.com/r/docs/683243/25.3/quartus-prime-pro-edition-user-guide-timing-analyzer/correlating-constraints-to-the-timing-report)

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3。Release CTest **775/775**，Strict CDC 策略版本为 3。CLI 的正反例检查数值缺失、时钟对象类型、显式集合、通配符、同一对象上的多个时钟、静默查询以及合法负延迟。
- 对照上一安装包 CLI 的 **107 个固定真实工程配置**。106 个完全一致。Fuxi 的两条未知输入时钟诊断提前到时钟解析阶段，诊断集合、展开、RTL、时钟、CDC 和汇总一致。
- 从只读挂载的 DMG 运行包内 CLI 和原生 Qt。缺值用例返回分析错误，输入保持未归域。静默空端口用例触发未匹配约束，合法延迟对照通过。压缩包 CLI 与 DMG 的缺值用例结果一致。原生架构、本机签名、DMG 完整性和两份安装包的 SHA-256 均通过校验。
- Cam2DVI 原始工程与两份 Gowin 网表直接分析及导出后重载一致。与上一构建的展开、时钟、CDC、诊断和验收相同，包含 20 个时钟、7,006 个归域寄存器及 226 条路径。
- 用仅经输出别名转发的声明时钟做独立对照。时钟只出现在约束中且没有寄存器负载时，按设计对象查询仍能找到它。

已复现重复声明的一个误报。同一端口先后指定两个参考时钟且省略 `-add_delay` 时，目前仍会把先前的声明带入 CDC。输入延迟和输出延迟都能触发这个现象。 [Quartus 输入延迟覆盖规则](https://docs.altera.com/r/docs/683432/26.3/quartus-prime-pro-edition-user-guide-scripting/set_input_delay-quartus-sdc?contentId=afI1cSuXys8PEWaDspdDgg) · [Quartus 输出延迟覆盖规则](https://docs.altera.com/r/docs/683432/26.3/quartus-prime-pro-edition-user-guide-scripting/set_output_delay-quartus-sdc?contentId=cDH0WHI1oS~jfjKxeRSHhQ)

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/port-delay-validation-packages"
```
