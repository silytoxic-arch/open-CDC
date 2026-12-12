# macOS 豁免附件保存与回退

CLI 和桌面端共用保存入口。首次把豁免文件加入已保存的工程时，命令先完成豁免文件和工程清单的暂存，再发布豁免文件和清单。清单发布失败时删除本次新建的豁免文件，或将原文件恢复到原路径。回退受阻时，错误会指出故障和仍可用的原文件备份。APFS 使用同目录交换保留旧文件，HFS+ 使用临时硬链接保留旧文件。

同一工程的并行附加操作按固定顺序获取相关目录锁，重读清单后分配豁免 ID，并合并各自的文件引用。保护覆盖程序运行中可检测的发布失败。进程若恰在两次发布之间被强制终止，磁盘上可能只留下第一份修改。

后续阶段在 macOS 上补充了[重开工程时的中断恢复](stage-macos-waiver-attachment-recovery.md)。

## 复现与回归

只读清单下，基线返回 1，先打印豁免添加成功并留下未被清单引用的文件。候选版本在暂存失败时返回 1，保持清单字节一致，新目标保持不存在。另用 ACL 允许读写清单但禁止替换，强制在发布步骤失败。APFS 和 HFS+ 均实测撤回新目标，已有豁免文件恢复原内容和 inode。恢复后无暂存文件，成功输出也未出现。

将清单放到独立的满盘 APFS 映像，把豁免目标放到仍可写的卷上。新建和更新两种情况都返回 1，清单和已有豁免文件保持原内容，新目标保持不存在。

在 APFS 和 HFS+ 上均对同一清单并行添加 16 个分布于两个目录的豁免文件。清单保留全部引用，原条目和 16 个新条目的 ID 均不同。CLI 回归覆盖两个目录的并行附加以及清单暂存和发布失败。桌面 CTest 覆盖规则命中、输出跨域和时序例外的豁免操作。

以安装包同版 CLI 对比 109 个固定工程配置。分析退出码、诊断、展开、RTL、时钟模型、CDC、Strict CDC 判定和建议约束均与基线一致，分析 JSON 通过命名管道接收。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.8.3。Release 构建启用警告即错误。936 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略为 152。

只读挂载 DMG 并完整解包 TGZ，核验 arm64、本地应用签名和 SHA-256。包内 CLI 均通过清单发布失败的回退及并行附加检查。包内桌面应用以 Cocoa 通过 Strict CDC 启动测试，并执行实际添加、编辑和删除豁免的自测。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/waiver-attach-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/waiver-attach-packages"
```
