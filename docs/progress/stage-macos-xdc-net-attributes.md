# macOS Vivado 网络属性筛选

以本地提交 `e642423` 和 Strict CDC 策略 158 为基线。Microwatt 的 Arty A7 XDC 第 635 行使用 `MR_FF` 筛选首级同步器网络，再将结果用于 `set_false_path -through`。随工程生成的 LiteEth RTL 把 `MR_FF` 和 `DONT_TOUCH` 声明在同一组首级信号上。基线报告属性不可用并跳过例外。[原始 XDC](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/fpga/arty_a7.xdc#L635) · [生成的 LiteEth RTL](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/liteeth/generated/arty/liteeth_core.v#L1276-L1303)

macOS 的 Vivado 网络筛选可读取信号自身的 HDL 属性，要求信号声明带有效的 `DONT_TOUCH` 或 `KEEP`。属性值绑定到所选物理网络位。缺少属性或同名属性值冲突时，结果为未知，取反也保留未知。必要时按 `&&` 和 `||` 的完整表达式判定。综合生成的额外属性仍依赖实际网络证据。[AMD 自定义信号属性](https://docs.amd.com/r/en-US/ug901-vivado-synthesis/Example-with-Custom-Attribute-on-Hierarchy-VHDL) · [Vivado get_nets](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/get_nets)

## 验证

使用本地固定上游提交 `f341bed306a9a7281bf65200df8cc1f0a002617d`。Microwatt 核心许可文件标注 CC BY 4.0。工程声明的 Arty A7-35 器件是 `xc7a35ticsg324-1L`。独立复现使用原始 `liteeth_core.v` 的顶层 `liteeth_core`，保留 XDC 第 635 行，另行定义 10 ns 系统时钟和两个 40 ns MII 时钟。

原始筛选选中七个首级信号的 27 个位。其中总线 `xilinxmultiregimpl10` 的六位均命中，`xilinxmultiregimpl11` 的命中数为零。候选读取了原始例外，12 条现有跨域的逐路径报告一致。进入被标记寄存器的跨域止于捕获边界，例外选择的是首级输出网络。两版导出的 RTL IR 逐字节一致。候选解除这条例外对应的未命中和不支持选项阻断。其他 Strict CDC 阻断及计数一致，两版均退出 5。

CLI 专项使用不同实例、显式为假的属性、未保留的网络、同名冲突和同总线相邻位。基线在集合断言处失败，候选把路径例外只绑定到左侧实例的一个标记位。原生 macOS 的 131 项定向 CTest 和 992 项完整 CTest 均通过。

对照 109 个固定的 SystemVerilog 和 VHDL 工程配置。Microwatt Arty A7 的 `fixed` 和 `jtag` 配置各多解析一条例外，分别解除一项未命中和一项不支持选项阻断。两个配置的其他阻断计数一致，板级时钟分析的变化仅涉及约束统计。109 个配置的 CDC 路径、验收通过或失败判定、CLI 退出码和建议 SDC 一致，两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误。应用版本 0.96.1，Strict CDC 策略 159。

原生 Cocoa 验证了 LiteEth 复现和 CLI 专项的验收判定。DMG 和 TGZ 分别通过应用签名、arm64 架构、系统 Tcl 链接、Cocoa 专项、Messages 搜索和完整 CLI Strict CDC 验收。两个构建包的 SHA-256 均通过校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-net-attributes-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-net-attributes-packages"
```
