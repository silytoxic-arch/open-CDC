# macOS 工程清单与豁免文件保存

工程清单保存和豁免新增、更新、删除共用 macOS 文件写入器。使用独占的同目录暂存文件，成功写入并关闭后再发布。导入命令未指定 `--force` 时，只允许创建新目录项。指定 `--force` 时，原有符号链接作为目录项被替换，其目标保留。编辑通过有效符号链接引用的豁免文件时，链接保留，实际豁免文件更新。

OpenCDC 持有豁免目标目录的锁直到本次读取、修改和发布完成，以免多个 OpenCDC 进程从同一旧版本写回。保护以单个文件为单位。首次添加豁免时，豁免文件和工程清单分别保存。如果随后写回清单失败，已经保存的豁免文件可能仍在磁盘上。

后续阶段在 macOS 上补充了[首次附加豁免文件时的回退](stage-macos-waiver-attachment-rollback.md)。

## 复现与回归

给导入目标或豁免文件预置一个指向旁边文件的 `.tmp` 符号链接。基线仍返回 0，旁边文件被覆写，正常目标最终变成符号链接。候选版本保持旁边文件的 SHA-256 与链接本身，保存正常目标。系统限制进程可写入的文件大小时，强制导入和删除豁免都返回失败，原文件 SHA-256 一致，且没有遗留暂存文件。

同一豁免文件发起 24 个并行新增请求。基线有 20 个请求返回成功，最终只保存 19 条。候选对相同数量的请求全部成功，24 个 ID 完整保留。再并行删除指定的 12 条后，剩余 ID 与预期集合一致，并保留指向豁免文件的符号链接。另向同一新清单发起 12 次并行导入，恰有一次在未指定 `--force` 时发布成功。

对清单已引用但尚不存在的豁免文件，24 个并行新增也全部保存。在独立 APFS 映像写入填充数据直至返回 `ENOSPC` 后，强制导入和新增豁免分别返回 1 和 2，两份原文件 SHA-256 均保持一致。HFS+ 上的工程创建、强制替换、首次新增和删除豁免均通过。

用与安装包一致的 CLI 在 109 个固定工程配置上与基线对照，比较了退出码、诊断、展开、RTL、时钟模型、CDC、Strict CDC 判定和建议约束文本。结果一致。JSON 仍通过命名管道接收。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.8.3。Release 构建启用警告即错误，936 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略为 152。

只读挂载 DMG 并完整解包 TGZ 后检查 arm64、应用本地 ad hoc 签名和 SHA-256。用包内 CLI 复跑工程导入、豁免编辑、报告写入和固定 DVI 工程导出。用包内桌面程序通过 Cocoa 打开有效工程，Strict CDC 通过。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/config-atomic-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/config-atomic-packages"
```
