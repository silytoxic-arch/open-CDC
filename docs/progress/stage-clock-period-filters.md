# 按数值周期筛选时钟

基线为本地提交 `3248f8d`，OpenCDC 0.96.1。旧构建无法按周期筛选。另有一个时钟传播缺口，显式生成时钟如果依赖尚待计算周期的分频时钟，会一直保持未知。下游模型可能提前采用配置的输入周期。

`get_clocks -filter` 现在对时钟模型中的 `PERIOD` 进行数值比较，支持 `==`、`!=`、`<`、`<=`、`>` 和 `>=`。操作数为有限的纳秒值，可写为小数或科学计数法。未知周期保持未知，取反也不会选中它。逻辑组合可依据其他已知条件确定匹配。 [Vivado get_clocks](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/get_clocks) · [Vivado CLOCK 属性](https://docs.amd.com/r/2023.2-English/ug912-vivado-properties/CLOCK)

周期计算会先解析主时钟，再计算下游时钟。只有主时钟的周期不可用时，生成器才采用已有的输入周期配置。循环依赖保持未知。最小工程以 10 ns 为起点，依次经过推导分频、显式生成时钟和推导分频，得到 20 ns、40 ns 和 80 ns。旧构建的第二级为空，第三级采用了配置值并报告 200 ns。修复后，第三级沿用主时钟并报告配置偏差。单独验证了主时钟真正不可用时仍可使用配置周期。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3，项目告警作为错误。Release CTest **790/790**。CLI 用例选择 20 ns 的同步参考时钟，严格验收通过。改为筛选小于 20 ns 的周期后，选中 13 ns 的异步参考并保留输出跨域。非有限操作数会阻止验收。
- 将固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937` 的 CSI2Rx 原工程导出到本地，在独立约束副本中按 1.35 至 1.36 ns 选择两条 HDMI 延迟的生成时钟。新旧筛选条件得到一致的 12 个时钟、两条输出延迟及 66 条 CDC 路径。时钟位置比较忽略约束副本的文件路径。
- 对照上一安装包的 **107 个固定真实工程配置**，102 个完全一致。其余五个仅有时钟周期、频率或周期来源变化，所有配置的 CDC 可用性与结果一致。DE2-115 的两路发送时钟补齐为 8 ns，Fuxi 的 `clk_sck` 补齐为 50 ns，MiSTVGA 的 `ssram_clk_out` 补齐为 10 ns。两个 BrianHG DDR3 配置以主时钟计算 VGA PLL 频率，得到 148.5 MHz。语料脚本的三个 BrianHG 配置也核对了先前已确认的 `HDMI_TX_INT` 方向诊断和当前错误、告警数量。
- 只读挂载 DMG 后运行 arm64 CLI 与原生 Qt，三个 Strict CDC 用例结果一致。压缩包 CLI 的报告与 DMG 一致，比较时忽略启动时间和运行耗时。另从压缩包验证了混合分频链的 80 ns 周期。
- Cam2DVI 原工程和公开 Gowin 网表通过直接分析及导出后重开对照。与上一构建相比，诊断、展开、时钟、CDC 和 Strict CDC 结果一致，包含 20 个时钟、7,006 个归域寄存器和 226 条路径。已校验 DMG 完整性、本地临时签名及两份安装包的 SHA-256。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/clock-period-filters-packages"
```
