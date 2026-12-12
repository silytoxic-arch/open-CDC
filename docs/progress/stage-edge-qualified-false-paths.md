# 按时钟边沿解析假路径

基线为本地提交 `cfabe85`，OpenCDC 0.96.1。DE2-115 的 Quartus RGMII 约束为不同的发起和捕获边沿组合排除 setup 或 hold 检查。旧构建跳过这些约束。现在 `set_false_path` 保留时钟集合上的 `-rise_from`、`-fall_from`、`-rise_to`、`-fall_to`，以及独立的 `-setup` 和 `-hold` 限定。边沿匹配使用归域后的极性，包括时钟路径中的反相。 [Quartus 命令参考](https://docs.altera.com/r/docs/683432/26.1/quartus-prime-pro-edition-user-guide/set_false_path-quartus-sdc?contentId=FwYDyjdoAMAtneXvulJElQ) · [Vivado 命令参考](https://docs.amd.com/r/2024.1-English/ug835-vivado-tcl-commands/set_false_path?contentId=S8NnJuxJ4rpyl59CEj3TpA)

同一有向边沿组合的两项检查都被排除后，时钟到时钟的限定例外会让该组合进入异步 CDC 检查。只排除单项检查的例外会保留现有 CDC 路径及其风险。单条聚合路径存在多个可能的时钟组合时，只有覆盖全部组合的例外才可作为该路径的豁免匹配条件。输出端口例外也要求两项检查覆盖实际路径。全局时钟关系仍按已有时钟模型计算。

边沿限定当前支持时钟集合。端口或引脚的信号跳变、`-rise_through`、`-fall_through` 等未建模的限定继续报告诊断。无法解析的时钟也会报告未匹配。实际 setup 和 hold 裕量由 STA 工具计算。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3，项目告警作为错误。Release CTest **796/796**。测试覆盖反相的生成时钟、发起方向、捕获边沿、不同边沿的 setup 与 hold、DDR 输入聚合路径以及未匹配时钟。
- verilog-ethernet 的 MIT 许可 DE2-115 工程固定在 `77320a9471d19c7dd383914bc049e02d9f4f1ffb`。目标为 Cyclone IV E `EP4CE115F29C7`，顶层 `fpga`。用原始工程和约束对照，路径例外从 43 条增加到 59 条，告警从 38 条降到 22 条，16 条 CDC 路径、同步结构和时钟关系逐项一致。
- 按当前 SV 和 VHDL 语料脚本的项目及目标清单，对照 **109 个固定真实工程配置**。108 个配置的所有比较字段一致。DE2-115 仅有上述诊断、约束统计和告警计数变化。全部配置的 CDC 结果一致。
- 只读挂载 DMG 后执行五个 Strict CDC 用例，arm64 CLI 与原生 Qt 应用的通过状态和阻断原因一致。压缩包 CLI 与 DMG CLI 的报告一致，比较时忽略运行时间。DMG 完整性、应用本地临时签名和两份包的 SHA-256 校验通过。
- 从 DMG 重跑 Cam2DVI 与公开 Gowin 网表对照。诊断、展开、时钟、CDC 和 Strict CDC 与上一构建一致，包含 20 个时钟、7,006 个归域寄存器和 226 条 CDC 路径。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/edge-false-paths-packages"
```
