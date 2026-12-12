# Quartus 缺失层次引脚与显式别名

基线为本地提交 `1ced23f`，软件版本为 OpenCDC 0.96.1。旧版在找不到 `u|typo|clk` 时忽略缺失的中间层级，绑定实际存在的 `u|clk`。缩减工程因此错误地建立主时钟、应用输入延迟并通过 Strict CDC。[Quartus 层次引脚查询说明](https://docs.altera.com/r/docs/683243/25.3/quartus-prime-pro-edition-user-guide-timing-analyzer/using-the-get_pins-command)

Strict CDC 策略 23 移除了按外层端口猜测的方法，缺失的路径按未匹配处理。支持的生成引脚名称继续从内置模型的别名声明读取，并支持对实际实例层级加实体名限定。缩减工程的错误路径现在产生 `CON-UNMATCHED`，严格验收退出码从 0 变为 5。相同工程使用实际的层次引脚时通过验收。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**870/870 项 CTest** 通过。命令行和 Qt 用例覆盖错误路径、实际引脚和静默的空查询，前端用例覆盖真实模型的两种别名写法与拼错的 PLL 引脚。
- 完整 MiSTVGA 使用提交 `6de2899da398524183b22484d996498793a50589`，Arria V GX `5AGXFB3H4F35C4`，顶层 `a5gx_mistvga_top`。`ssram_clk_out` 仍为 10 ns，主时钟仍来自 `u_ssram_pll.altpll_component.clk[0]`。内置重配置模型中缺失的 `reg_init[0]` 仍报告未匹配。841 个寄存器归域、316 条 CDC 路径、诊断集合和严格验收退出码 3 与基线一致。[MiSTVGA 原始时钟约束](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/a5gx_mistvga.sdc#L6)
- **109 个工程配置**的时钟模型、CDC 路径和严格验收结论与基线一致。5 个配置仅改变诊断顺序，两版均报告 2,860 项 `CDC-UNDRIVEN`。
- arm64 DMG 应用通过本地临时签名校验，DMG 与 tar.gz 的 CLI 与本机构建逐字节一致，两种包均通过 SHA-256 校验。包内 CLI 和 Cocoa 应用在四个正反用例给出一致的严格验收结论。Cam2DVI 默认 60 Hz 配置的分析结果与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/quartus-pin-alias-packages"
```
