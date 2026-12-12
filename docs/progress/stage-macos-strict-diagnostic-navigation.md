# 从 Strict CDC 阻断项定位诊断

基线为本地提交 `944902e`，OpenCDC 0.96.1，Strict CDC 策略版本 3。原桌面报告列出阻断原因和计数，定位诊断需在 Messages 里手工查找。导出的 HTML 也缺少诊断注释。DE2-115 的 TCK 声明位置此前能在 CLI JSON 找到，导出 HTML 时丢失。

桌面报告的 **View messages** 用产生阻断计数的同一规则筛选消息。选择有位置的诊断后，**Open source** 打开文件并高亮报告行。**Show all messages** 恢复全部诊断。更换工程会清除筛选。HTML 报告在诊断类阻断项旁提供指向首条相关诊断的链接，并保留诊断注释和源位置。由路径统计等生成的阻断项仍显示原有计数与原因。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3，项目告警作为错误。Release CTest **801/801**。用例覆盖普通通过、信息级诊断、分析错误、自动顶层、JTAG 约束、精确筛选、恢复消息、源位置跳转及 HTML 特殊字符转义。
- 从 DE2-115 原工程导出 HTML，逐项核对 21 条告警和 17 条未匹配约束的链接与原始诊断。JTAG 注释保留了原始 `fpga.sdc` 第 12 行位置。CLI 严格验收仍以退出码 5 结束，阻断明细和 16 条 CDC 路径与基线一致。
- 在 **109 个固定真实 SV 和 VHDL 工程配置**上，对照上一安装包的 `--require-clean` JSON。严格验收、诊断、展开、时钟、RTL、CDC 和汇总完全一致。
- 从只读挂载的 DMG 运行原生 Qt 和 arm64 CLI，三个用例的通过状态与阻断明细一致。DE2-115 的原生界面额外核对了消息筛选与源文件跳转。Cam2DVI 的诊断、展开、时钟、CDC 和验收结果与基线一致，包含 20 个时钟、7,006 个已归域寄存器和 226 条 CDC 路径。DMG 完整性、应用本地临时签名和两份包的 SHA-256 均通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/strict-diagnostic-navigation-packages"
```
