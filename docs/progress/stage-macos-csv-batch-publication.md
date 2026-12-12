# macOS CSV 分组发布

CLI 和桌面端共用四张 CSV 的写入流程。普通单链接目标在全部暂存成功后才开始发布。同一输出目录的普通导出通过目录锁协调。发布失败时，已经替换的目标恢复原文件，已经创建的目标移除。如果回滚受到外部改动或权限限制，错误会列出恢复失败的目标和仍可取回的原文件路径。

目标中存在管道、设备、多硬链接文件或卷无法提供可回滚的发布时，整组沿用逐表写入语义。普通表的发布通过逐文件换名完成，外部读者可能观察到发布中的状态。进程被强制终止时也可能留下部分更新或暂存文件。CLI 同次请求的 HTML、JSON 等其他报告各自发布。

## 复现与回归

给第四张表添加禁止删除的 ACL，允许暂存并在换名阶段拒绝替换。基线返回导出失败，同时更新了前三张表。修复后，CLI 和桌面端均报告第四张表，保留原有表的字节，移除本次新发布的表和暂存文件。解除 ACL 后重新导出，四张表全部生成。

本机另核对了第四张表因写权限失败时的 inode 和字节、输出目录锁被占用时的拒绝与重试、四张 CSV 与基线的字节一致性，以及管道和多硬链接目标的直接写入行为。

用临时 ExFAT 和 Journaled HFS+ 磁盘映像核对了新建和覆盖。两个卷上的四张表都与基线逐字节相同，目录中没有遗留暂存文件。ExFAT 在可回滚发布返回不支持时使用逐表写入。HFS+ 的第四张表发布失败后，原表的 inode 和字节也都成功恢复。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。936 项本机 CTest 全部通过，三个桌面编辑用例均实际执行了 ACL 回滚场景。软件版本为 0.96.1，Strict CDC 策略为 152。

最终 CLI 与基线对照了 109 个 HDL 工程配置。退出码、诊断、RTL、CDC、时钟分析、Strict CDC 判定和建议约束一致。

只读挂载 DMG 并完整解包 TGZ。两个包都通过 arm64 架构、应用 ad hoc 签名和 SHA-256 核验。包内 CLI 和 Cocoa 桌面端均执行了 CSV 发布失败回滚和正常重试。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/csv-batch-release-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/csv-batch-release-packages"
```
