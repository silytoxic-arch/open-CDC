# 追溯 Quartus 专用 JTAG 时钟

基线为本地提交 `c0532b0`，OpenCDC 0.96.1。DE2-115 约束在缺失的 `altera_reserved_tck` 顶层端口上声明时钟，再创建异步组。旧构建仅将组引用显示为未知时钟。现在分析器保留有效 TCK 声明的名称和位置，遇到组的精确引用时给出带声明位置的提示。专用端口名称按 Quartus 文档列出的 TCK、TMS、TDI、TDO 及可选 nTRST 精确匹配。拼写错误和通配模式无法获得专用端口提示。 [Quartus JTAG 时序约束说明](https://docs.altera.com/r/docs/683081/22.2/quartus-prime-timing-analyzer-cookbook/jtag-signals?contentId=HqsgrDMGTE4REitNdjYy5w)

缺失的 TCK 声明不会生成 RTL 时钟。如果实际数据 I/O 延迟引用此声明，报告警告并保留数据归域缺口。真实存在的 TCK 端口仍正常建域，实际异步组对它生效。Strict CDC 继续通过 `unmatched-constraints` 阻断所有未核实的约束。布线后的 JTAG 时序由 Quartus Timing Analyzer 验证。

## macOS 本机验证

- 本机 macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3，项目告警作为错误。Release CTest **798/798**。用例覆盖 Tcl 变量中的空端口集合、拼写错误、通配和混合目标、实际 RTL TCK，以及把缺失 TCK 用作真实数据端口的参考时钟。
- verilog-ethernet 的 MIT 许可 DE2-115 工程固定在 `77320a9471d19c7dd383914bc049e02d9f4f1ffb`。目标为 Cyclone IV E `EP4CE115F29C7`，顶层 `fpga`。原工程告警由 22 条变为 21 条，消失的告警改为带 TCK 声明位置的提示。全部 17 条未匹配诊断仍阻断 Strict CDC。时钟分析和全部 16 条 CDC 路径逐项一致。
- 对照 **109 个固定 SV 和 VHDL 工程配置**。108 个配置的所有比较字段一致，DE2-115 仅修改了上述 JTAG 诊断和汇总。全部配置的时钟和 CDC 结果一致。
- 挂载 DMG 后执行三个 Strict CDC 用例，arm64 CLI、原生 Qt 和压缩包 CLI 的通过状态及阻断原因一致。通过 DMG 完整性、应用本地临时签名及两份安装包的 SHA-256 校验。
- 从 DMG 重跑 Cam2DVI 与公开 Gowin 网表的对照。诊断、展开、时钟、CDC 和 Strict CDC 与上一构建一致，包含 20 个时钟、7,006 个归域寄存器和 226 条 CDC 路径。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/fitter-jtag-packages"
```
