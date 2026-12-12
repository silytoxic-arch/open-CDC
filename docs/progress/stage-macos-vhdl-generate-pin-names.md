# macOS VHDL 生成块寄存器引脚

基线 `4df14d8` 的 Strict CDC 策略 156 已能执行 Vivado 引脚 Tcl 正则。Digilent 同步器原始 `Sync.xdc` 第 4 行仍报告引脚未命中和例外跳过。该约束按 `ReRegister.iIn_q.*/(CLR|PRE)` 查询复位引脚。VHDL 进程在 `ReRegister` 生成块内写入外层信号 `iIn_q`。[Digilent 原始 XDC](https://github.com/Digilent/vivado-library/blob/0362ce72d39eebc400fdabacff706ee7fa8ad564/ip/Sync_v1_0/src/Sync.xdc#L2-L4)

macOS VHDL 前端给这类寄存器记录实际展开的生成块或块路径。Vivado 单元和引脚名称查询使用这个别名，并继续把匹配结果绑定到原有实例、信号和物理位。嵌套生成块及生成索引均来自展开结果。映射到多个信号的同名别名会被排除。支持名称模式和正则，报告及 `NAME` 属性继续使用原 IR 名称。Vivado 综合还可能根据层次展开设置生成其他拼写。[Vivado 层次名称](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Hierarchical-Names)

## 验证

固定 Digilent 提交 `0362ce72d39eebc400fdabacff706ee7fa8ad564`，使用原始 `Sync.vhd`、`SyncAsync.vhd` 和 `Sync.xdc`。其中 `SyncAsync.vhd` 标注 BSD 3-Clause。顶层为 `Sync`，`kStages=2`，RTL 测试未指定器件型号。独立测试约束声明 10 ns 的 `InClk` 和 13 ns 的 `OutClk`。

将输入和复位定时到 `InClk` 时，Strict CDC 基线退出 3，并报告两条未命中诊断。候选解析三条例外，仍因一条 CDC 违规退出 3。将复位定时到 `OutClk` 的对照中，基线对进入 `Sync.iIn_q` 的复位路径报告时钟关系未知，Strict CDC 退出 5。候选将 `Sync.xdc` 第 4 行绑定到该路径并按异步分析，Strict CDC 仍因一条 CDC 违规退出 3。两个配置在基线和候选上的 `--dump-ir` 输出分别逐字节一致。

专项包含两级嵌套生成块、两个索引、名称模式、单元和引脚正则、规范名称与别名重叠、错误位和不存在的生成块。验收检查选中的位及复位例外，同时确认另一位的复位路径继续参与分析。专项在基线失败，候选通过。定向 CTest 121 项通过，完整 CTest 992 项通过。

对照 109 个固定 SystemVerilog 和 VHDL 工程配置。除策略版本外，诊断、时钟分析、CDC 路径、Strict CDC 判定、CLI 退出码和建议 SDC 一致。两版分别报告 2,856 条 `CDC-UNDRIVEN`。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3，Release 启用警告即错误。应用版本 0.96.1，Strict CDC 策略 157。

原生 Cocoa 验证了 Digilent 工程和专项。DMG 和 TGZ 中的应用分别通过签名、arm64 架构、系统 Tcl 链接、Cocoa 专项、Messages 搜索和完整 CLI Strict CDC 验收。两个包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/vhdl-generate-pin-names-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/vhdl-generate-pin-names-packages"
```
