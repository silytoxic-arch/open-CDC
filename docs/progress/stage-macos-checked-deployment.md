# macOS 本地开发包的发布前启动验证

在 macOS 桌面会话中构建 `opencdc-macos-app-checked`，先打包并签名，再由启动检查器打开临时应用、观察主窗口并退出实例。检查成功后，才将应用替换到常用的本地路径。安装失败、启动失败或已有实例运行时，保留上次发布的应用，并清理本次的临时打包目录。

设置 `OPENCDC_MACOS_STAGING_ROOT` 可将临时打包和检查放在另一个已有目录。输出卷有已发布应用时，先尝试用 APFS 文件克隆复用原包，再同步并核对签名后发布。

## 本机验证

测试环境为 macOS 15.3.1、arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.10.3 Release。

```sh
cmake --build build --config Release --target opencdc-macos-app-checked
ctest --test-dir build -C Release -R '^package\.macos_development_app$' --output-on-failure --no-tests=error
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
```

- 打包夹具验证上次中断后的恢复、安装失败、检查失败、检查跳过和成功发布。检查程序在发布前核对暂存包及其前一版本。各用例验证签名、实际保留的版本和临时目录清理。
- 本机 1094 项 CTest 全部通过。用位于 RAM 盘且路径含空格的目录运行实际 `opencdc-macos-app-checked`。暂存应用的主窗口连续可见四秒，进程正常退出后才发布。发布路径的可执行文件摘要发生变化，最终包通过 arm64 架构与严格签名验证。
- 完成后复查为 0 个 OpenCDC 进程。暂存目录和上次包的临时备份均已清理，RAM 盘已卸载。
