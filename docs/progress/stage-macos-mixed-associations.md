# 拒绝混合语言绑定中冲突的关联

基线为本地提交 `3b62640`，OpenCDC 0.96.1。六个最小复现分别覆盖 SystemVerilog 实例的重复端口、重复泛型、端口关联方式混用、泛型关联方式混用，以及 VHDL 实例的端口切片重叠和位置式关联出现在命名关联之后。旧版 Strict CDC 均返回 `0`，新版均返回 `1`。重复名称按 VHDL 的大小写规则识别，显式留空也占用该关联。重复、重叠及 VHDL 关联顺序诊断会记录首次关联的位置。

SystemVerilog→VHDL 使用 `FE-MIXED-PORT` 和 `FE-MIXED-PARAM`，VHDL→Verilog 使用 `VHDL-PORT-MAP`。VHDL 支持先使用位置式关联，再用命名关联连接不重叠的字段或切片。既有通配、输入默认值和合法输出留空行为保持一致。Strict CDC 沿用策略版本 4。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **830/830**。覆盖不同大小写的重复名称、留空关联、两种关联语法、混接顺序、切片重叠与不重叠以及原生 Qt 验收。
- ao486 MiSTer 固定提交 `628ddbcb101f836812981b06367b5080161fad4f`，测试覆盖 BSD 许可的 VGA 和 RAM RTL，目标为 Cyclone V `5CSEBA6U23I7`，顶层 `sys_top`。保留 `sys/sys_top.sdc` 和 `ao486.sdc`。原工程仍有 1,523 条路径、零分析错误。工作副本给 `plane_ram_0.clk_a` 加入指向另一时钟的 `.CLK_A` 后，旧版报告 1,562 条路径，新版定位两处关联。在另一份副本中，对 `altsyncram.address_a` 的完整关联加入重叠的位 0 关联后，新版也准确阻断。
- 对照 **109 个固定 SV/VHDL 工程配置**。时钟归域、CDC 路径、诊断内容及原有验收结论一致。4 个配置的既有诊断顺序有差异。
- 只读 DMG 原生 Qt 和 CLI 验证八个定向用例和 Template MiSTer。包内 CLI 复验 ao486 原工程和两种冲突，并确认 Cam2DVI 保持原有报告。DMG 和压缩包的定向 JSON 一致，DMG 完整性、应用本地临时签名和 SHA-256 校验均通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "$PWD/mixed-associations-packages"
```
