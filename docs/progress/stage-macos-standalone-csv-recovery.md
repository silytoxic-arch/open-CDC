# macOS 独立恢复 CSV 报告

使用 `opencdc recover-csv <目录>`，或者在桌面端选择 **File → Recover CSV Export…**。只需选择已有的 CSV 输出目录，即可恢复报告并检查内容。恢复操作会分别报告恢复旧表、保留已完整发布的表，或该目录中没有待恢复的导出。命令成功返回 0，文件检查或恢复错误返回 2，并给出相应路径。

两个入口复用自动恢复的目录锁、卷身份和文件状态核对。发现目标或恢复记录已变化时，程序保留文件和记录并报告原因。常规 CSV 导出继续在开始发布前检查待恢复状态。

## 复现与回归

在第一张表发布后中止基线进程，并移走临时工程清单。重试导出因工程无法打开而退出，目录保持混合状态。本轮独立入口由 CLI 接受报告目录，用例在报告目录内运行，覆盖部分发布、全部发布、恢复再次中断、外部编辑、重复执行以及目录不存在。桌面编辑自测核对无打开工程时菜单可用，以及空目录和缺失目录的反馈。

本机复测移走工程后的恢复，先占用输出目录锁，确认操作返回错误并保留记录。释放锁后，通过输出目录的符号链接运行恢复，四张旧表的 inode 和字节均与中断前一致。再次执行返回没有待恢复导出。无记录时，恢复保留已有的悬空输出链接。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。936 项本机 CTest 全部通过，三个桌面编辑用例均验证了无工程的恢复入口。软件版本为 0.96.1，Strict CDC 策略为 152。

最终 CLI 的 109 个 HDL 工程配置与基线一致，包括退出码、诊断、展开、RTL、时钟分析、CDC、Strict CDC 判定和建议约束。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 arm64、应用 ad hoc 签名和 SHA-256 校验。两个包内的 CLI 都运行了独立恢复场景，桌面端在 Cocoa 下验证了无工程的恢复入口和正常导出。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/standalone-csv-recovery-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/standalone-csv-recovery-packages"
```
