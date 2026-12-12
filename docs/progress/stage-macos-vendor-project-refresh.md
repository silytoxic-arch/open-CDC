# macOS 厂商工程重跑刷新

基线 `2988981` 的 Cocoa 自测先从 Quartus `.qpf` 打开原修订，再从外部更改 `PROJECT_REVISION`。点击 **Run** 后，窗口仍使用旧 `.qsf` 的配置。取消也会保留与新修订无关的报告。

从厂商文件打开工程时，桌面会记录原入口和显式选择的 Gowin `.vo`。Run 通过同一导入器重读原工程。导入得到的源文件、顶层、约束、分析选项或诊断发生变化时，窗口采用新配置并清除旧结果。对于等价配置，取消后仍可查看上一轮结果。重新导入失败时，Messages 显示原始诊断，旧报告和导出入口随结果清除。

在桌面工程编辑器中确认修改后，Run 使用当前编辑的配置。另存为原生 OpenCDC 工程后，Run 以新清单为入口。

## 回归验证

`gui.vendor_refresh` 通过实际 Run 动作测试等价重跑、Quartus 修订切换、缺失 `.qsf` 后修复、Gowin 综合设置里的顶层变化、所选网表缺失和恢复、桌面编辑及另存。它核对实际展开的顶层、明确选择的 `.vo` 和旧结果的有效期。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

15 项定向 CTest、964 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与前一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个 Apple Silicon 包均通过应用 ad hoc 签名、SHA-256 校验和包内 Cocoa 回归。首次 TGZ 验证因本地磁盘空间不足中断。清理经比对可从历史归档恢复的临时副本后，原 TGZ 通过完整的解包回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" --vendor-refresh-test
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/vendor-refresh-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/vendor-refresh-packages"
```
