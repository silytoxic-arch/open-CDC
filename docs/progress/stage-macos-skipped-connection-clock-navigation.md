# 从跳过连接定位时钟

macOS 的 **Skipped Connections** 可通过 **Locate clock** 或双击 **Capture / reference clock** 跳转到 Clock Tree。已知一个采样或参考时钟时直接定位；同一连接有多个不同的采样时钟时，从菜单选择。只要时钟相同，上升沿和下降沿共用一个菜单项。无已知时钟或参考时钟名称不唯一时禁用定位。查看输出时序约束仍可双击约束位置列。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 构建启用编译警告即错误。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 5
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --output-coverage-test "$fixture"
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --output-coverage-test "$fixture"
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
```

- Cocoa 和 offscreen 覆盖回归通过。`create_clock -add` 夹具使同一寄存器具有两个实际采样时钟，菜单可跳到另一时钟且保留当前明细行。定时输出可从参考时钟列直达其时钟树，约束位置列仍打开原 SDC。无采样时钟的锁存器禁用定位。
- 全量 CTest 串行通过 1,102 项，用时 68.44 秒。测试前后均无 OpenCDC 进程。
