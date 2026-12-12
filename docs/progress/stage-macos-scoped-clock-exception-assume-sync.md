# 按时钟边沿和检查类型保留未知跨域

基线为本地提交 `24728bb`，OpenCDC 0.96.1、Strict CDC 策略 140。最小工程的 A 向周期未知的 `clk_b` 传输数据。只含时钟选择器的 `set_false_path -setup -rise_from ... -rise_to ...` 使用 `PERIOD` 筛选捕获时钟。基线报告成员待核验，在项目启用 `assume_sync` 时仍省略实际匹配边沿的跨域。Strict CDC 因项目策略和未匹配诊断返回 5。

策略 141 在同步推断前，按发射时钟、捕获时钟、边沿和适用检查核对只含时钟选择器的路径例外。成员资格或限值无法确认时，匹配的未知跨域继续参与检查。寄存器路径的 CDC-010 诊断列出例外来源位置。对输出使用仍未覆盖的 setup 或 hold 检查。最小工程恢复一条跨域并保留退出码 5。

七个专项场景覆盖上升沿、下降沿、发射沿不匹配、setup 输出、hold 输出、已确认的边沿例外以及单侧时钟选择的未知最大延时。上升沿和下降沿用例各只保留相应的寄存器路径。setup 和 hold 用例各只保留对应的输出。已确认的例外仍报告异步路径。未解析限值的单侧选择保留两条匹配路径。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0，板级工程器件为 `GW5AST-LV138FPG676AES`。临时工程使用原始 DVI TX 网表、语料的 `cam2dvi_tx` 封装和 Gowin 原语。保留 `cam2dvi_tx-base.sdc` 的 `pixel` 时钟与输入延时，替换第二份约束，并启用 `assume_sync`。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
set_false_path -setup -rise_from [get_clocks pixel] -rise_to [get_clocks serial -filter {PERIOD > 0}]
```

基线报告 `serial` 成员无法确认，跨域路径为零。策略 141 保留六条 `pixel` 到 `serial` 的未知跨域，所有六条路径都有 CDC-010 诊断。Strict CDC 均返回 5。报告采用 DVI TX 接口模型。

109 个固定 SystemVerilog 和 VHDL 工程配置完成基线对比。诊断、时钟分析、跨域报告、验收结论和建议 SDC 均一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

本机使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 构建启用警告即错误。专项 CLI 测试通过，本机 CTest 共 933 项通过。

只读挂载 DMG 后，通过包内 CLI、Cocoa 界面和 HTML 报告复核七个专项场景。完整解包 TGZ 后，通过包内 CLI 和 Cocoa 界面复核上升沿场景。两包均核对 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/scoped-clock-exception-assume-sync-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/scoped-clock-exception-assume-sync-packages"
```
