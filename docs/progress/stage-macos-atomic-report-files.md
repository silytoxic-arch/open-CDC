# macOS 命令行报告原子替换

macOS CLI 在目标目录创建暂存文件。成功写入并关闭后发布普通报告。写入已有文件失败时保留原内容，写入新文件失败时保持最终路径不存在。符号链接保留，写入其目标。替换保留已有报告的权限、所有者和组，并复制 ACL 与扩展属性。新报告遵循进程的 `umask` 和目录继承规则。暂存需要在目标目录创建及重命名文件的权限。[Apple fcopyfile 文档](https://developer.apple.com/library/archive/documentation/System/Conceptual/ManPages_iPhoneOS/man3/fcopyfile.3.html)

保护以单个文件为单位。多个 CSV 或 SVG 中，先完成的文件可先发布。命名管道、设备文件、多硬链接文件和已有文件系统压缩标记的文件沿用直接写入，可保留原有流式或 inode 行为。直接写入失败时可能留下部分内容。

## 复现与回归

已有完整 IR 时，通过文件大小限制触发写入失败。基线返回 2，原文件被截断为 0 字节。候选版本返回 2，原文件的 SHA-256 一致，新报告的失败导出也保持最终路径不存在。允许先写入 1024 字节、再中断 HTML 时得到相同结果。回归还检查符号链接目标、硬链接的共享内容，以及替换后保持的权限和扩展属性。

本机 APFS 另测了 ACL、目录 ACL 继承、禁止删除的报告、只读文件、`umask` 和悬空符号链接。禁止删除的目标在拒绝发布后保留原文件，暂存文件被清理。在独立 APFS 映像触发 `ENOSPC` 后，旧报告的 SHA-256 一致，新报告路径不存在。独立 HFS+ 映像通过创建和替换测试。本机尝试的 ExFAT 映像无法挂载。

使用与安装包一致的 CLI 对比了 109 个固定工程配置的分析退出码、诊断、展开、RTL、时钟模型、CDC、Strict CDC 判定和建议约束。结果与基线一致。JSON 报告通过命名管道接收，建议约束通过普通文件接收。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.8.3。Release 构建启用警告即错误，936 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略为 152。

只读挂载 DMG 并完整解包 TGZ。验证两包的 arm64 架构、本地 ad hoc 签名和 SHA-256。包内 CLI 复跑原子替换、权限和 ACL 回归及固定 DVI 工程导出。两包的桌面程序均以 Cocoa 打开有效工程并通过 Strict CDC。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/report-atomic-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/report-atomic-packages"
```
