# macOS 桌面 Strict CDC 报告

基线为 `54578e266adf095b03c83921f5fe250dad6ac1ca`，OpenCDC 0.96.1，Strict CDC 策略版本 2。

基线对自带的 smoke 工程执行 `analyze --require-clean --html` 时返回 5，终端列出审查项，生成的 HTML 缺少验收判定。桌面报告原来也只有普通分析摘要，评审人需要另跑 CLI 才能得到严格判定。

- 桌面状态栏显示 **Strict CDC passed** 或 **Strict CDC blocked**。点击可打开报告并定位到包含策略版本、阻断代码、计数和原因的区域。更换工程会清除判定。取消重跑会保留最近一次已发布的结果和判定。
- 桌面 HTML 导出和 CLI 的 `--require-clean --html` 使用与 CLI JSON 一致的验收结果。桌面导出完成后原子替换目标文件。策略仍为版本 2。

## 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3 上，Release CTest 750 项全部通过。三个新增桌面用例覆盖通过、信息级约束诊断阻断和 HDL 分析失败。取消回归核对原判定保留，CLI 用例核对 HTML 判定、策略和阻断代码。
- 固定的 Cam2DVI 原始工程及其两份公开网表保持 20 个时钟、7,006 个归域寄存器和 226 条路径。CLI 返回 5，八类阻断在 JSON、CLI HTML 和磁盘映像内运行的原生 Qt 桌面及其导出报告中一致。其中有 219 条时钟关系未知的路径和 129 条协议条件待验证的路径。展开、时钟、CDC 和验收结果与基线逐项一致。工程输入、约束与器件见 [Cam2DVI 验证](stage-gowin-netlist-import.md)。
- CPack 生成 arm64 DMG 和 TGZ。DMG 校验、应用临时签名完整性、包内 GUI 和 CLI、两种文件的 SHA-256 校验全部通过。本次为本地开发构建。

```sh
cmake --build build/macos-gui --config Release --parallel 5
ctest --test-dir build/macos-gui -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/macos-gui/CPackConfig.cmake -C Release -B build/macos-packages
```
