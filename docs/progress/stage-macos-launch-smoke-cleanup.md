# macOS 启动检查和进程清理

此前的手动启动检查每次都新建一个 OpenCDC 实例，窗口检查结束后没有退出这些实例。启动验证现在由同一个命令发起和收尾。

```sh
bash tools/macos/check-app-launch.sh /path/to/OpenCDC.app
```

检查先验证应用签名，再用 Launch Services 打开冷启动实例。它检查该实例的主窗口是否连续可见四秒，并请求正常退出。窗口检查超时或命令被中断时，工具也会等待测试实例退出。如果应用拒绝正常退出，工具会强制退出此次测试实例并返回失败。已有相同包标识的运行实例或正在执行的启动检查时，会在启动前退出本次检查。

## 本机验证

使用 macOS 15.3.1、arm64、Apple Clang 17.0.0 和 Qt 6.10.3 Release 包。

- 运行 `bash -n tools/macos/check-app-launch.sh`，并用 Apple Clang 的 `-Wall -Wextra -Werror` 编译原生检查器。
- 对已签名的 `OpenCDC.app` 运行启动检查。1918 × 928 的主窗口连续可见四秒，应用正常退出。用 `ps` 复查，后台 OpenCDC 进程数为 0。
- 用签名的 AppKit 夹具验证无窗口、取消、并发检查、已有实例和拒绝正常退出。无窗口与取消时关闭测试实例，同时发起的检查被拒绝，预先打开的实例继续运行，拒绝退出的测试实例由检查器强制关闭。
- 运行 `ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error`，1093 项全部通过。严格 CDC 与安装检查的临时文件写入 RAM 磁盘。

实机检查覆盖本机 arm64 桌面会话。启动检查依赖 Launch Services 返回测试实例。系统在超时前没有返回实例时，命令报告失败。
