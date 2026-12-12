# 按端口位应用输入和输出延迟

基线为本地提交 `f364855`，OpenCDC 0.96.1。最小工程分别在数据输入和寄存器输出上重复声明两个参考时钟。旧构建保留了被覆盖的时钟，两个用例都因多报一条跨域而返回 Strict CDC 退出码 5。

CDC 现在按声明顺序和目标端口位选取生效延迟。输入归域沿连线找到实际输入位。输出保留端口位自身的身份，因此共享驱动的两个输出仍可独立覆盖。显式 `-add_delay` 保留先前声明，后续普通声明仍可覆盖它们。未知或无法唯一解析的时钟不会覆盖先前的有效约束。报告中的约束数量仍按成功解析的声明统计。

XDC 和默认 SDC 模式分别处理最小与最大分析。覆盖到相同参考时钟边沿时，继续区分上升和下降数据转换。Quartus 模式覆盖同一端口位上的其他参考时钟及边沿，包括其他最小／最大分析上的声明。Quartus 工程导入、显式方言设置和已识别的 Quartus 专用命令可以选中该模式。 [Vivado 输入延迟](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Add-Delay-Input-Delay-Command-Option) · [Vivado 输出延迟](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Add-Delay-Output-Delay-Command-Option) · [Quartus 输入延迟](https://docs.altera.com/r/docs/683432/26.3/quartus-prime-pro-edition-user-guide-scripting/set_input_delay-quartus-sdc?contentId=afI1cSuXys8PEWaDspdDgg) · [Quartus 输出延迟](https://docs.altera.com/r/docs/683432/26.3/quartus-prime-pro-edition-user-guide-scripting/set_output_delay-quartus-sdc?contentId=cDH0WHI1oS~jfjKxeRSHhQ)

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3。Release CTest **778/778**。回归覆盖输入和输出覆盖、总线部分覆盖、共享驱动的输出、时钟对象别名、DDR 边沿、Quartus 显式及自动识别，以及无法解析的替代时钟。
- 用上一安装包 CLI 复核最小用例，输入和输出各多报一条跨域。新安装包的两个覆盖用例均返回 0，两个显式追加用例均返回 5，无法唯一解析的替代时钟返回 1 并保留先前的输出跨域。只读挂载 DMG 后，原生 Qt 与 CLI 的 Strict CDC 结果一致。压缩包 CLI 的五组 JSON 报告与 DMG 一致，比较时忽略启动时间和运行耗时。
- 对照上一安装包 CLI 分析 **107 个固定真实工程配置**。诊断、时钟、展开、RTL、CDC 和汇总均一致。
- Cam2DVI 原工程与两份 Gowin 网表的直接分析和导出后重开结果一致。与上一构建对照，诊断、展开、时钟、CDC 和严格验收相同，包含 20 个时钟、7,006 个归域寄存器及 226 条路径。
- 验证了 DMG 完整性、包内 CLI 和 Qt 的 arm64 架构、应用的本地临时签名，以及两份安装包的 SHA-256。

另一个最小工程复现了目标方向校验缺口。对输出别名 `q` 使用 `set_input_delay` 时，当前构建会把原本未归域的输入 `d` 归入该时钟，并通过 Strict CDC。对输入 `d` 使用 `set_output_delay` 则会产生一条以 `d` 为目标的输出跨域。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/port-delay-overwrite-packages"
```
