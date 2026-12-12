# 自动选择顶层的 Strict CDC 验收

基线为本地提交 `7adba27`，OpenCDC 为 0.96.1。缺少显式顶层的 Gowin 工程可按层级深度和实例数选择一个根模块。最小用例中，带缺失 IP 的 `board` 被排除，自动选择了时钟约束同样适用的 `auxiliary`。基线策略 2 对自动选择返回 0，显式选择 `board` 返回 1 并报告缺失模块。

策略 3 将 `FE-AUTO-TOP` 纳入 `unconfirmed-top-selection`，报告自动选择排除了其他根模块。普通分析仍提供所选设计及选择诊断。工程可明确指定顶层，或使用 `topSelection: all` 分析全部根模块。只有一个候选根时无需显式确认。

## 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3。Release CTest 752 项通过。用例覆盖最小 Gowin 工程、保存后的 OpenCDC 工程、分析全部根模块、两种显式顶层和自动推断单个根模块。
- 从只读挂载的 DMG 运行，自动选择返回 5。显式选择 `board` 返回 1，显式选择 `auxiliary` 返回 0。CLI 的 JSON、HTML 和包内原生 Qt 一致报告新阻断项。DMG、临时签名和 SHA-256 校验通过。
- 107 个既有 SystemVerilog、Verilog 和 VHDL 工程配置的展开、时钟、RTL 和 CDC 结果与基线一致。NESTang 和 Tang Mega SD 卡音频工程各增加一类阻断，原有阻断及退出码 5 均保留。输入分别来自 Sipeed 固定提交 `e23949a0a77381b94960cbc4e97a7c5e5ba8d222` 和 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`。将 NESTang 顶层显式设为 `NES_Tang20k` 后，该阻断消失，27 条路径及其他阻断保持一致。
- Cam2DVI 使用原始明确顶层、两份公开网表和原始约束，20 个时钟、7,006 个归域寄存器和 226 条路径保持一致，Strict CDC 仍返回 5。详见 [Cam2DVI 输入与验证](stage-gowin-netlist-import.md)。

```sh
ctest --test-dir build/macos-gui -C Release -R 'strict_cdc|analyze_strict' --output-on-failure
ctest --test-dir build/macos-gui -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/macos-gui/CPackConfig.cmake -C Release -B build/macos-packages
```
