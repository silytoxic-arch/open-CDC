# macOS 重新挂载后的豁免恢复

新写入的附件恢复日志为版本 2，分别记录工程卷和豁免卷的文件系统 UUID。原卷重新挂载到原路径后，恢复先核对 UUID，再用当前设备编号检查原有 inode、大小和时间戳。UUID 不匹配时保留已有文件和日志，并报告 `PRJ-RECOVER`。版本 1 日志和系统无法提供 UUID 的卷沿用原设备编号检查。[Apple getattrlist 文档](https://github.com/apple-oss-distributions/xnu/blob/main/bsd/man/man2/getattrlist.2)

本次验证覆盖进程被强制终止后正常卸载、重新挂载到原路径。断电后的恢复和变更挂载路径仍待验证。

## 复现与回归

在两次发布之间强制终止子进程，正常卸载测试卷。先挂载另一个镜像占用旧设备编号，再挂载原卷。旧版在 HFS+ 的编号从 `16777237` 变为 `16777241` 后误报清单被改动。候选版本在 HFS+ 和 APFS 上都补齐了清单引用，并删除暂存及日志。APFS 测试的设备编号从 `16777239` 变为 `16777243`。

分别以另一独立 HFS+ 镜像替换工程卷和豁免卷，并确认替代卷复用了原内核设备编号。两种情况均因 UUID 不匹配而拒绝恢复。测试文件和日志保持原字节。换回原卷后可以恢复。另以基线程序生成真实的版本 1 日志，候选版本在原挂载期间成功恢复。

工程保持在 APFS、仅将 HFS+ 豁免卷重新挂载时也成功恢复。另用 Cocoa 桌面程序重开设备编号已变化的 HFS+ 工程，核对清单引用已补齐且暂存已清理。

CLI 回归在实际生成的版本 2 日志上分别替换两侧 UUID，验证拒绝写入，再仅修改设备编号，验证保持 UUID 时能继续恢复。

用与安装包一致的 CLI 对照 109 个固定工程配置。诊断、展开、RTL、CDC、时钟模型、Strict CDC 判定、建议约束和分析退出码均与基线一致。JSON 通过命名管道接收。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.8.3。Release 构建启用警告即错误，936 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略为 152。

只读挂载 DMG 并完整解包 TGZ，核验 arm64、本地应用签名和 SHA-256。包内 CLI 复跑 UUID 检查，以及 HFS+ 或 APFS 的实际重新挂载恢复。包内桌面应用通过 Cocoa 启动和豁免自测。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/waiver-remount-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/waiver-remount-packages"
```
