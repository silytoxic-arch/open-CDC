# 保留受未解析时钟级例外影响的跨域方向

基线为本地提交 `33b22bc`，OpenCDC 0.96.1、Strict CDC 策略 139。最小工程从已约束的 A 向周期未知的 `clk_b` 传输数据。时钟级 `set_false_path` 用 `PERIOD` 筛选目的时钟，成员资格无法确定。基线报告例外成员待核验。在项目设置为 `assume_sync` 时，基线省略了 A 到 `clk_b` 的路径。Strict CDC 仍因项目策略和诊断返回 5。

策略 140 在计算未知时钟关系时跟踪时钟级例外可能覆盖的发射时钟和捕获时钟。成员资格、保存的 Tcl 集合或数值限值无法核验时，相关未知方向继续参与 CDC。已确认的时钟级例外仍可确立异步方向，已有物理同步关系与独立的反向关系仍使用原有证据。最小工程现报告一条关系未知的跨域，并在时钟关系中标出时序例外的位置。

七个专项场景覆盖未解析的启动或捕获成员、周期表达式限值、失效的集合快照、显式确认优先、筛选排除和已验证的同步关系。双向 RTL 用例只保留受影响的一条跨域。显式确认的方向报告为异步，另外两个正例没有跨域路径。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0，板级工程器件为 `GW5AST-LV138FPG676AES`。临时工程使用原始 DVI TX 网表、语料的 `cam2dvi_tx` 封装和 Gowin 原语。保留语料的 `cam2dvi_tx-base.sdc`，其中定义 `pixel` 和输入延时。将派生约束文件换成以下例外，并设置 `unknownClockRelation` 为 `assume_sync`。此时 `serial` 为可识别但周期未知的物理时钟。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
set_false_path -from [get_clocks pixel] -to [get_clocks serial -filter {PERIOD > 0}]
```

基线报告例外成员无法确认，跨域路径数为零。策略 140 保留六条从 `pixel` 到 `serial` 的路径，关系均为未知，并给出例外的源文件位置。Strict CDC 均返回 5。报告继续使用 DVI TX 接口模型。

109 个固定 SystemVerilog 和 VHDL 工程配置完成基线对比。诊断、时钟分析、跨域报告、验收结论和建议 SDC 均一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

本机使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 构建启用警告即错误。专项 CLI 测试通过，本机 CTest 共 933 项通过。

只读挂载 DMG 后，通过包内 CLI、Cocoa 界面和 HTML 报告复核七个专项场景。完整解包 TGZ 后，通过包内 CLI 和 Cocoa 界面复核捕获时钟筛选未解析的场景。两包均核对 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/clock-exception-assume-sync-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/clock-exception-assume-sync-packages"
```
