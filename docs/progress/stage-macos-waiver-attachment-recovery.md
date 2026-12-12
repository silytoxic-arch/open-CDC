# macOS 豁免附件中断恢复

OpenCDC 在首次附加豁免的两份暂存文件关闭后、发布前，在清单所在目录创建仅该用户可读写的恢复日志。重开工程时核对文件身份和时间戳。如果两份文件都还未发布，则保留原状并清理暂存。如果豁免已发布但清单尚未发布，则完成清单发布。如果两份文件已发布，则清理剩余暂存和日志。运行中的写入持锁时，其他读取方可继续读取当前完整的清单。检测到外部更改时报告 `PRJ-RECOVER` 并保留日志。

恢复范围为同一次文件系统挂载期间的进程中断。断电、掉盘和重新挂载后的恢复留待验证。

后续阶段验证了[原卷重新挂载到原路径后的恢复](stage-macos-waiver-remount-recovery.md)。

## 复现与回归

使用仅在测试进程中加载的动态库，在指定的重命名调用前后发送 `SIGKILL`。基线在发布清单前被终止后，豁免文件含有新条目，原清单仍缺少引用。候选版本在开工程时自动补齐引用并清理暂存。

分别在发布豁免前、发布清单前、发布清单后三个时间点强制终止。APFS 和 HFS+ 上，新建和已有豁免文件六种组合均可连续重新打开两次，最终状态符合各自的发布进度，没有剩余日志或暂存文件。另在中断后直接修改原清单，候选拒绝恢复写入并保留外部修改、现有豁免文件和恢复日志。

通过 Cocoa 桌面程序打开清单发布前被终止的临时工程，核对磁盘上的清单已加入豁免文件引用，恢复日志和暂存文件已清理。

清单在 HFS+、已有豁免文件在 APFS 的测试也通过。清单发布前终止后，重开工程成功补齐跨卷引用，两处目录的暂存均已清理。

用与安装包一致的 CLI 对比了 109 个固定工程配置。分析退出码、诊断、展开、RTL、时钟模型、CDC、Strict CDC 判定和建议约束均与基线一致。分析 JSON 通过命名管道接收。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.8.3。Release 构建启用警告即错误，936 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略为 152。

只读挂载 DMG 并完整解包 TGZ 后核对 arm64、应用本地签名和 SHA-256。包内 CLI 复跑三个中断点的新建及已有豁免组合。包内桌面应用通过 Cocoa 启动及豁免自测。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/waiver-recover-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/waiver-recover-packages"
```
