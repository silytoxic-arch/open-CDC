# 解析 VHDL 配置规格的泛型映射

本阶段以本地提交 `91b9782` 为基线，版本为 OpenCDC 0.96.1。旧版把带绑定泛型映射的组件标为未解析，最小用例中无法报告受泛型控制的跨时钟路径。新版先绑定每个实例的组件泛型，再在配置规格的声明作用域中求值，将结果传给实体。用例 `EN => ACTIVE and PERMIT` 选择了含跨域寄存器的架构分支，报告 `top.src` 到 `top.u.q` 的路径。实例显式传入 `ACTIVE => false` 时没有跨域路径。

绑定泛型映射支持命名、位置式关联、切片和类型实参。省略的实体泛型及 `open` 使用实体默认值。多个实例应用同一个 `for all` 规格时各自求值。未声明泛型、重复关联、规格之后才声明的名字及非静态表达式均阻止 Strict CDC 通过。绑定层端口重映射和 `use configuration` 继续以未支持的 RTL 报告。映射分层参考 [IEEE P1076 工作组草案第 6.5.7.2 节](https://eda-twiki.org/twiki/pub/P10761/WorkingGroupDocumentsPrivate/P1076-2008-conditional.pdf)。Strict CDC 使用策略版本 4。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **834/834** 通过，包含 CLI、原生 Qt 和安装树。
- Open Logic 固定提交 `d9f123aae1c6022288782668067311f9794da0a2`，采用 PSI HDL Library License 1.0。测试顶层 `fixture` 将组件的 `BUS_WIDTH=8` 和 `HALF_DEPTH=8` 通过 `Width_g => BUS_WIDTH` 与 `Depth_g => 2 * HALF_DEPTH` 映射给未改动的 `olo_base_fifo_async`。使用原 profile 的 SDC/Tcl 约束。旧版返回 0 条可分析路径，新版与直接传入 `Width_g=8` 和 `Depth_g=16` 的对照在 IR、时钟、9 条 CDC 路径、RTL、诊断和验收上逐项一致。
- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**。时钟分析、CDC 路径和验收结论一致，`CDC-UNDRIVEN` 均为 2,860 条。6 个配置的诊断仅有排序差异。
- 挂载并验证 arm64 DMG，运行其中的原生 Qt 和 CLI，通过 14 个定向用例，并复核 Open Logic、Cam2DVI 和 Template_MiSTer。归档包与 DMG 的用例 JSON 结果在统一源路径后逐项一致。应用使用本地 ad hoc 签名，DMG 和 `.tar.gz` 的 SHA-256 校验均通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "$PWD/native-vhdl-configuration-generics-packages"
```
