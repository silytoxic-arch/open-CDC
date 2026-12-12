# macOS 虚拟输入时钟的采样归属

基线为 `edd212f`，Strict CDC 策略为 267。缩小的 DDR 用例把同一个虚拟输入时钟用于一组输入边沿，RTL 用两个独立的 125 MHz 物理时钟采样。基线分别通过同周期规则跳过两个物理时钟的跨域路径，严格验收返回 0。新版从实际输入依赖收集同周期采样时钟，仅在全部可用候选均属同一已核验时钟族时使用源同步推断。多个无已证实关系的物理时钟族或未解析的同周期采样分支触发 `CDC-SOURCE-SYNC-AMBIGUOUS`，匹配的未决路径在 `assume_sync` 模式下也保持可见。显式时钟分组与已完整覆盖的路径例外继续生效。建议 SDC 标记这类歧义，等待核对后再建议分组。 [Vivado 输入延迟与采样边沿](https://docs.amd.com/r/2025.1-English/ug903-vivado-using-constraints/Input-Delays?contentId=DpAwnxjmTQEE8xjlRg9NXA) · [DDR 输入约束语法](https://docs.amd.com/r/2023.2-English/ug903-vivado-using-constraints/Use-of-set_input_delay-Command-Options)

原始歧义用例在新版返回 5，并保留四条接收路径。定向回归覆盖同一时钟的两个边沿、共用主时钟的相移时钟、已核验的时钟门控、同一虚拟时钟约束多个端口、显式异步分组、完整与部分路径例外。单一已核验采样时钟族继续按源同步接口处理。此推断用于 CDC 分类，外部时延及相位仍由工程约束和 STA 核验。

Colorlight 核对沿用 GPL-3.0 的 `bbawj/fpga-web` 提交 `ed4bd598986f767e80843a0399f815a6d265e94e`。目标为 ECP5-25K、CABGA256、速度等级 7，顶层为 `top`，配置为 `SYNTHESIS=1`、`DEBUG=1`、`TCP_ECHO_EN=0`。原始 LPF 尚未声明 RGMII 接收数据的输入时序，整板报告仍列出十条 `phy0_rxc` 双边沿采样记录。 [原始 Colorlight LPF](https://github.com/bbawj/fpga-web/blob/ed4bd598986f767e80843a0399f815a6d265e94e/pinout.lpf#L62-L84)

Colorlight 的时钟、RTL 及 CDC 结果在归一化运行时间和策略版本后逐项一致。仍能解析 492 个寄存器的时钟，报告 118 条内部跨域路径及两条输出跨域，严格验收返回 5。

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
opencdc analyze colorlight.ocdc.json --quiet --require-clean --json colorlight.json --html colorlight.html --suggest-sdc colorlight.sdc
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

本机 CTest 的 1,090 项测试全部通过。挂载 DMG 后核验 app 签名、GUI 与 CLI 的 arm64 架构，以及系统 Tcl 运行时依赖。包内 CLI 和 Cocoa 界面复测单一时钟、已核验门控、歧义、`assume_sync` 和完整路径例外。另核验 Colorlight 结果、时钟矩阵和后台报告导出。

本地安装包为 `OpenCDC-0.96.1-macos-arm64.dmg`，SHA-256 为 `1123eb1f70ff84ff9fdb4741e1793e6f9e5a7d44df80ff5e1f343201c69ff5a5`。

使用同一本机严格配置对照策略 266 与 267，共核验 110 个 FPGA 工程配置，覆盖 SystemVerilog、VHDL、混合语言及 Gowin Cam2DVI 网表。去除运行时间与策略版本字段后，110 份 JSON、诊断顺序、退出码和建议 SDC 全部一致。
