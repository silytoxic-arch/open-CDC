# macOS 开发构建启动

基线为 `c427b00`。该阶段的封装版通过窗口检查，原始开发 bundle 经 Launch Services 启动后持续无窗口。本次确认该进程仍存活，两秒的进程采样都停在 `dyld` 的 `open` 调用中。其可执行文件的 Qt 运行路径指向应用外的本地 SDK，进程没有装入 Qt 或 Cocoa。从终端在桌面会话中运行同一可执行文件的 `--version` 可正常返回。现有证据支持将故障定位在这次 Launch Services 动态库加载，具体系统阻塞原因尚未确认。

新的本地构建目标复用安装包的 Qt 部署和签名流程。它先在暂存目录安装并验证应用，再发布到构建目录的 `local-macos/<配置>/OpenCDC.app`。部署失败时原应用仍可打开，目标可以重试。

## 验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
cmake --build build --config Release --target opencdc-macos-app --parallel 6
codesign --verify --deep --strict build/local-macos/Release/OpenCDC.app
otool -l build/local-macos/Release/OpenCDC.app/Contents/MacOS/OpenCDC
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
open -n -a build/local-macos/Release/OpenCDC.app
```

新增目标生成包含 Cocoa 插件且签名可验证的 arm64 应用。主程序的唯一运行路径是 `@executable_path/../Frameworks`。刻意传入不存在的安装目录后，已有可执行文件的校验和与应用签名保持原样。随后重试在固定路径成功发布。Colorlight 板级工程的原生 Cocoa 时钟图验证通过。

首次将测试进程的临时文件放在 HFS+ RAM 卷时，源码历史用例的同长度、保留修改时间的原地更新检查失败。恢复系统临时目录后，该用例和全部 1,093 项 CTest 通过。

通过 Launch Services 从 `local-macos/Release/OpenCDC.app` 冷启动，相隔四秒两次看到同一进程的主窗口。
