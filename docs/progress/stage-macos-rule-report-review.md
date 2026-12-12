# macOS 规则汇总审查

基线 `bc770c4` 的报告包含规则命中数。原生 Cocoa 回归确认这些数字无法直接打开对应命中。

点击命中数会打开 Rule Violations，临时显示该规则的所有命中，包括已豁免的条目。这个集合与报告数字使用同一分析结果。双击命中沿用现有的路径、示意图和源码导航。豁免按钮跟随当前命中的可编辑性。

**Back to rule filters** 恢复此前的筛选和选中项，原先没有选择时返回空选择。在临时审查中切换规则会保留最初的返回位置。重新分析会退出临时审查，并按原有的唯一已验证指纹匹配恢复旧命中。切换工程后会丢弃旧的汇总链接。

## 回归验证

`gui.rule_report_review` 使用已豁免的 `cdc_advanced` 工程。测试读取实际报告链接，核对两条已豁免的 CDC-005 命中及 CDC-006 路径导航。还验证原筛选、选中项和豁免操作的恢复，以及无命中规则、清空结果、重新分析时的行为。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

10 项定向 CTest、989 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与上一阶段本地 TGZ 中的二进制逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 Apple Silicon 架构、应用 ad hoc 签名和 SHA-256 校验。包内应用均通过规则导航、豁免命中、路径联动和筛选恢复的原生 Cocoa 回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --rule-report-review-test ../worktree/examples/cdc_advanced/cdc_advanced_waived.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/rule-report-review-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/rule-report-review-packages"
```
