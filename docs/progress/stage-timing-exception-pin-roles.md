# 保留时序例外的目的引脚

基线为本地提交 `0106913`，OpenCDC 0.96.1。一个由独立时钟驱动的使能信号跨入 `CE` 时，旧版会匹配只指向 `D` 的 false path，随后按时序例外选择的豁免可以使 Strict CDC 通过。另一用例中，同一触发器的异步清零和置位由两路信号驱动，选择其中一个引脚会误覆盖另外一路。

显式寄存器目的引脚现在分别匹配数据、使能、同步清零或置位、异步清零或置位。同步与异步复位按实际复位值逐位匹配。异步控制还核对具体信号。只指向寄存器时钟引脚或输出引脚的选择没有可应用的 CDC 目的端点。实例端口的查询沿真实连接追溯，外部同一信号接入两个端口时，每个端口仍有独立的匹配范围。 [Vivado 时序例外](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/set_false_path) · [FDRE 引脚](https://docs.amd.com/r/2023.2-English/ug953-vivado-7series-libraries/FDRE) · [FDCE 引脚](https://docs.amd.com/r/2024.2-English/ug953-vivado-7series-libraries/FDCE) · [FDPE 引脚](https://docs.amd.com/r/2025.2-English/ug953-vivado-7series-libraries/FDPE?contentId=whV1y7ysJpxw4PTrouJnCw)

## 本机验证

在 macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3 下运行。Strict CDC 策略版本为 3。

- **772/772** 项 Release CTest 通过。回归覆盖 `D/CE/R` 各自的选择、时钟及 Q 引脚、同一单元的 `CLR/PRE`、层级端口共用信号以及不同位使用不同复位值。CLI 流程验证 `D` 约束下针对使能跨域的豁免未命中，`CE` 对照可匹配豁免。
- 用上一安装包的 CLI 对照了 **107 个固定真实工程配置**。约束诊断、展开、RTL、时钟、CDC 和汇总全部一致。
- 从只读挂载的 DMG 运行原生 Qt 和 CLI。`D` 用例保留未豁免的使能跨域并被 Strict CDC 阻断，`CE` 对照通过。压缩包中的 CLI 给出相同的 `D` 用例报告。架构、临时签名、DMG 完整性和两份安装包的 SHA-256 校验均通过。
- 同一 DMG 验证了 Cam2DVI 原始 Gowin 工程和两份综合网表。直接分析和导出后重载一致，保持 20 个时钟、7,006 个归域寄存器、226 条路径。诊断、展开、时钟、CDC 和验收与上一构建一致。

另有一项已复现的端口时钟归属问题。两位输入总线分别用 `set_input_delay` 指定不同的时钟时，当前按整条网络汇总输入时钟。两位直接连到同一时钟采样的输出时，分析器会把同域的输出位也报告为跨域。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/timing-pin-roles-packages"
```
