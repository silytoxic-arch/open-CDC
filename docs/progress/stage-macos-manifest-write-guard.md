# macOS 工程清单写入保护

命令行和桌面端保存工程时共用目录写锁及清单写入器。目录正在被另一个 OpenCDC 操作占用时，保存立即返回错误。存在待恢复的豁免附件时，保存保留清单和日志，并报告 `PRJ-RECOVER`。大小写不敏感卷上，同一符号链接的不同拼写按目录项身份查找已有日志。

桌面端保存回原工程时，核对编辑器上次读取或写入的清单字节和目标。如果磁盘上的版本已变更，返回 `PRJ-STALE`，保留正在编辑的项目以及磁盘版本。用户仍可把当前视图另存到新文件。桌面保存继续沿符号链接写入目标，命令行强制导入继续替换指定的目录项。[Qt QSaveFile 实现](https://github.com/qt/qtbase/blob/dev/src/corelib/io/qsavefile.cpp)

## 复现与回归

在豁免发布后、清单发布前终止进程。基线强制导入返回成功并覆盖保存中的清单，随后的重开返回 `PRJ-RECOVER`。候选对相同目标拒绝强制导入，工程、豁免和日志的 SHA-256 均保持一致，随后正常恢复。CLI 回归还以同一 APFS 符号链接的另一种大小写拼写尝试强制导入和重开，拒绝前者并成功完成后者。旧链接指向的另一份清单保持原字节。

占用测试工程目录的写锁后，强制导入返回 1，目标与暂存目录均保持原状。释放锁后导入成功。桌面自测覆盖原地址和符号链接的待恢复保护、同等长度的外部清单修改、可用的另存路径、重开后连续保存，以及刚附加豁免后再次保存。

使用与安装包一致的 CLI 对照了 109 个固定工程配置。分析退出码、诊断、展开、RTL、CDC、时钟模型、Strict CDC 判定和建议约束均与基线一致。分析 JSON 通过命名管道接收。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.8.3。Release 构建启用警告即错误。936 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略为 152。

只读挂载 DMG 并完整解包 TGZ，核验 arm64、本地应用签名和 SHA-256。两个包的 CLI 均通过保存保护、中断恢复和重新挂载复测，桌面应用在 Cocoa 下完成启动、豁免和工程编辑自测。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/manifest-guard-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/manifest-guard-packages"
```
