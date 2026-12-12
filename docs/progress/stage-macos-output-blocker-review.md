# macOS 输出阻断项审查

基线 `3a5e056` 的 **View outputs** 会改写 Output Ports 的豁免筛选。原生 Cocoa 测试从已豁免的 `dbg_led` 开始，打开 Strict CDC 输出阻断项后复现了原筛选丢失。

输出审查现在直接使用当前 Strict CDC 结果的匹配条件，临时显示计入阻断项的输出。在示例中只显示未豁免的 `sys_flag`。双击仍跳转到原 SDC 约束，豁免操作跟随当前记录。独立的输出时钟覆盖审查入口继续可用。

**Back to output filters** 恢复原筛选和选中项。此前未选中记录时返回空选择。重新分析退出临时审查，按唯一的已验证指纹恢复此前的输出。切换工程会清除该审查状态。

## 回归验证

`gui.output_blocker_review` 使用仓库的 `output_ports` 工程，验证报告动作打开正确的未豁免输出、跳转到原约束、重复打开不丢失返回位置、恢复空选择及重跑恢复。还验证切换工程后，旧链接无法重新打开结果。

`gui.output_coverage` 使用 `timed_output_mixed` 同时验证输出阻断项和缺少源时钟的连接。打开阻断项后仍可审查覆盖证据并定位 SDC，返回时恢复原来的空筛选结果。

原生 Cocoa 审查通过，定向 CTest 9 项通过，完整 CTest 990 项通过。Release 命令行二进制与上一阶段 TGZ 内的 `opencdc` 逐字节一致。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

从只读挂载的 DMG 和解压的 TGZ 分别启动原生 Cocoa 应用，两个包均通过输出阻断项和输出覆盖测试。两个包均通过 arm64 架构、应用临时签名和 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --output-blocker-review-test ../worktree/examples/output_ports/output_ports.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/output-blocker-review-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/output-blocker-review-packages"
```
