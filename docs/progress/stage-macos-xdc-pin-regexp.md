# macOS Vivado 引脚正则选择

基线 `f7e9669` 在 `get_pins -regexp` 上报告不支持，并使用通配符解释给定模式。Digilent 固定提交 `0362ce72d39eebc400fdabacff706ee7fa8ad564` 的 `Sync` 工程可复现，`SyncAsync.vhd` 标注 BSD 3-Clause。保留 `Sync.vhd`、`SyncAsync.vhd` 和未经改写的 `Sync.xdc`，在独立测试约束中声明 10 ns 的 `InClk` 和 13 ns 的 `OutClk`，将输入定时到 `InClk`。测试使用两级同步器。[Digilent 原始 XDC](https://github.com/Digilent/vivado-library/blob/0362ce72d39eebc400fdabacff706ee7fa8ad564/ip/Sync_v1_0/src/Sync.xdc)

macOS 的 Vivado 模式使用 Tcl 正则匹配完整名称。层次查询采用完整路径，查询只在当前实例作用域内选择对象。实例引脚和寄存器引脚按实际位保留身份，重叠表达式复用同一对象。带 `-filter` 的名称查询和 `-of_objects` 查询可在已建模属性上使用 Tcl 正则。 `-nocase` 作用于名称模式。非法表达式报告诊断，无法解析的对象继续留在 Strict CDC 审查中。[Vivado 引脚查询](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/get_pins)

原工程仍报告两条跨域。第 2 行的 `SyncAsyncx/oSyncStages.*/(PRE|CLR)` 现能选中复位引脚，复位路径获得原约束位置并按异步分析，CDC 规则继续报告违规。第 4 行的 `ReRegister.iIn_q` 综合层次名在当前 IR 中只有 `iIn_q`，继续报告未命中。Strict CDC 基线退出 5，候选退出 3。

## 验证

专项覆盖原复位表达式、总线物理下标、大小写、重叠表达式、Tcl 的单词边界过滤、连接到所选单元的引脚、实例边界及非法表达式。同一输入上的并列实例继续各自报告跨域。定向 CTest 100 项通过，完整 CTest 992 项通过。

对照 109 个固定 SystemVerilog 和 VHDL 工程配置。除策略版本外，诊断、时钟分析、CDC 路径和 Strict CDC 通过或失败的判定一致。CLI 退出码和建议 SDC 一致，两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3，Release 启用警告即错误。应用版本 0.96.1，Strict CDC 策略 156。

原生 Cocoa 已验证原始 Digilent 工程和最小专项。从只读挂载的 DMG 和解压的 TGZ 分别运行专项和 Messages 搜索测试。两个包均通过 arm64 架构、应用签名、系统 Tcl 链接、完整 CLI Strict CDC 和 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-pin-regexp-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-pin-regexp-packages"
```
