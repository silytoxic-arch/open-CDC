# macOS CSV 中断恢复

CLI 和桌面端在开始发布可回滚的 CSV 批次前，先在输出目录发布仅当前用户可读写的记录。下次在同一目录导出时，程序持有目录锁，检查记录里的目标、卷 UUID、文件身份和数据时间戳，再决定恢复动作。部分发布的批次恢复旧表并移除本次新增的表。已经全部发布的批次保留新表，只清理备份和暂存。

目标被改写、链接目标变化或备份不匹配时，恢复停止并报告涉及的路径，保留已有文件和恢复记录。恢复过程再次被强制终止后，下一次导出可以继续处理。恢复记录发布前被终止时，原表保持原样，可能遗留未登记的暂存文件。验证覆盖进程终止，外部读取仍可能观察到逐文件发布中的状态。ExFAT 和流式目标继续沿用逐表写入。

## 复现和回归

基线在第一张表换名后被强制终止。目录中留下了一张新表、三张旧表和四个暂存文件，重试后原暂存仍然存在。

回归通过系统换名调用注入终止，分别覆盖发布前、发布两张表后、全部发布后以及中断后外部编辑。部分发布的测试还会在第一次恢复换名时再次终止，然后重试。重试使用零长度限制阻止新导出写数据，以单独核对恢复后的旧表、已完整发布的新表，以及暂存文件是否得到清理。

在临时 Journaled HFS+ 映像上，中断发布两张表后重新挂载，再从回滚中核对原文件的 inode、字节和缺失表。临时 ExFAT 映像通过首次及重复导出测试。相关 CLI、豁免和桌面编辑专项测试全部通过。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。936 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略为 152。

最终 CLI 的 109 个 HDL 工程配置与基线一致，包括退出码、诊断、展开、RTL、CDC、时钟分析、Strict CDC 判定和建议约束。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 arm64、应用 ad hoc 签名和 SHA-256 校验。两个包内的 CLI 都运行了强制终止恢复回归，桌面端在 Cocoa 下通过正常导出、错误回滚和工程编辑自测。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/csv-recovery-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/csv-recovery-packages"
```
