# macOS Run/F5 重读工程清单

基线 `4ad42f9` 从外部替换原生工程清单后，桌面端 Run 仍使用窗口里原先加载的配置。外部新增的豁免文件因此无法进入新分析。

macOS 的 Run 菜单、工具栏按钮和 F5 共用同一动作，在启动前重读当前原生工程清单。清单字节或符号链接目标变化后启用新配置，并清除旧分析结果。重读失败则在 Messages 显示对应诊断，停止本次分析并停用旧报告。配置保持不变时，取消重跑仍可查看上次完整结果。未转换成原生清单的导入工程继续使用窗口内的配置。

## 复现与回归

Cocoa 自测在临时工程上触发实际 Run 动作，覆盖清单不变时取消、外部添加豁免后取消和重试、改向字节相同的链接目标、清单损坏时拒绝重跑和导出，以及修复后的恢复。自测验证新加入的豁免出现在分析结果中。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。定向 Cocoa 自测和全部 946 项本机 CTest 均通过。软件版本为 0.96.1，Strict CDC 策略版本为 152。CLI 与此前通过 109 个真实工程配置对照的构建逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 ARM64 架构、应用 ad hoc 签名和 SHA-256 校验。从两个包运行 Cocoa 应用，均通过清单重读、损坏及修复回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --manifest-refresh-test ../worktree/examples/smoke/smoke.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/manifest-run-refresh-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/manifest-run-refresh-packages"
```
