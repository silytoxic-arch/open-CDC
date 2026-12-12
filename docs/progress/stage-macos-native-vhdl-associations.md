# 校验纯 VHDL 实例的泛型和端口关联

本阶段以本地提交 `acfce45` 为基线，版本为 OpenCDC 0.96.1。四个最小用例分别复现了重复泛型、位置式泛型关联出现在命名关联之后、位置式端口关联出现在命名关联之后，以及整端口连接和单个位连接重叠。旧版 Strict CDC 对这四个用例返回 `0`。新版均返回 `1`，并在 `VHDL-GENERIC-MAP` 或 `VHDL-PORT-MAP` 的附注中标出前一处关联。

纯 VHDL 和 VHDL→Verilog 共用关联顺序与端口范围检查。纯 VHDL 泛型名按 VHDL 大小写规则识别，端口上的显式 `open` 计入已关联范围。测试确认合法的分片连接可还原为完整信号，留空的输入可采用默认值。Strict CDC 沿用策略版本 4。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest 通过 **832/832**，覆盖 CLI 的诊断和展开结果及原生 Qt 验收。
- Open Logic 固定提交 `d9f123aae1c6022288782668067311f9794da0a2`，采用 PSI HDL Library License 1.0。以独立模块 `olo_base_fifo_async` 为顶层，设置 `Width_g=8` 和 `Depth_g=16`，保留原 profile 的 SDC/Tcl 约束。将 `i_ram.Wr_Data` 改为等效的切片与位连接后，时钟分析、7 条 CDC 路径、RTL 统计、诊断和 Strict CDC 结果一致。额外加入重叠的位 0 关联时，旧版仍报告 7 条路径，新版定位两处关联并阻止 CDC 分析。
- 对照 **109 个固定 SV/VHDL 工程配置**。时钟分析、CDC 路径与验收结论一致，`CDC-UNDRIVEN` 诊断均为 2,860 条。5 个配置的既有诊断顺序有差异，复跑确认各条诊断的出现次数一致。
- 只读 DMG 验证 CLI 与原生 Qt 的 7 个定向用例，以及原生 Qt 的 Template MiSTer 工程。包内 CLI 复验 Open Logic 的原配置、合法分片和重叠关联，并确认 Cam2DVI 的分析报告与前一构建一致。DMG 和压缩包的定向 JSON 在忽略运行时间字段后相同。DMG 完整性、应用的临时签名和 SHA-256 校验均通过。本阶段为本地 arm64 构建。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "$PWD/native-vhdl-associations-packages"
```
