# macOS 单时钟黑盒跳过连接

时钟树、直接连接图及导出 SVG 在有覆盖缺口的卡片上显示 **Black-box skips**。选中时钟后点击 **Review skips** 可查看由该时钟采样的寄存器连接，以及以它为参考时钟的定时输出。明细保留驱动证据筛选，同一时钟在重跑后使用新结果恢复。

同一寄存器连接在一个时钟的多条边沿上只计一次。它属于多个时钟时可在各自的明细查看，时钟族计数仍对同族的跨时钟记录去重。无已知采样时钟的锁存连接仍保留在全工程明细。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 构建启用编译警告即错误。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot "$preview"
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --output-coverage-test "$fixture"
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
```

- Cocoa 和 offscreen 的时钟图与覆盖测试均通过。覆盖同一时钟多边沿、不同族及同族时钟、独立的定时输出参考时钟、无采样时钟的锁存器、无跳过项时隐藏入口，以及精确范围重跑恢复。
- 核对原生直接连接图截图，黑盒跳过数与 CDC 发现分别可见，卡片边框及 **Review skips** 按钮完整显示。同一视图导出的 SVG 含精确计数。
- 用 macOS Quick Look 渲染导出的 SVG，确认卡片末行和边框完整。全量 CTest 串行通过 1,101 项，用时 69.92 秒。测试前后均无 OpenCDC 进程。
