# macOS 重跑后恢复时钟族黑盒覆盖复核

从 **Family Overview → Review skips** 打开某个时钟族后，重跑同一工程会按名称、来源和种类匹配新结果中的族根。明细使用新一轮分析中的连接索引，保留当前可见的复核页。在匹配的时钟族内，最后一条跳过记录移走后可以查看零条记录。原族无法唯一匹配或已并入其他族时，显示当前工程的全部黑盒输出跳过项。

复现和回归均通过桌面 **Run** 动作重新加载工程。用例先添加时钟，使复核中的时钟编号发生变化，并把定时输出的参考时钟改到另一族。新结果同时有常规 CDC 路径，黑盒复核页保持可见，只剩匹配的四条记录。接着将寄存器移出原族，验证零条记录状态。最后替换族根，核对全工程黑盒列表显示六条记录，包括无捕获时钟的锁存器和定时输出。

## 本机验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，Release 启用编译警告即错误。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 5
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --output-coverage-test "$PWD/build/tests/strict_cdc_check"
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error \
  -R '^package\.install_smoke$'
```

基线在时钟编号变化后恢复复核范围的断言处失败。修复后，定向测试和扩展后的桌面回归通过。

全量运行通过 1,099 项。已安装应用的 Cocoa 用例在沙盒内访问 macOS 图形服务失败，在本机桌面会话中单独重跑通过，用时 3.36 秒。两次运行合计覆盖并通过全部 1,100 项。
