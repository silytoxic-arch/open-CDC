# macOS 重跑后恢复黑盒实例复核

重跑同一项目时，**Skipped Connections → Black-box outputs** 保留当前可见的复核页。指定驱动实例时，以层次实例名和模块名定位新结果中的唯一实例，使用新结果的索引及完整或不完整的驱动证据筛选。HDL 声明移动时仍会保留复核范围。原实例改名、消失或无法唯一匹配时，回到全工程黑盒连接。全工程证据筛选也可跨重跑恢复。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 启用编译警告即错误。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 5
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --output-coverage-test "$fixture"
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --output-coverage-test "$fixture"
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
```

- Cocoa 和 offscreen 覆盖用例通过。将两个黑盒对调后，内部驱动编号变化，仍保留原实例、不完整证据筛选及新结果的计数。存在 CDC 路径且时钟面板关闭时，重跑仍保留当前复核页。将实例改名后回到全工程，全工程证据筛选随后可保持。
- 完整 CTest 串行通过 1,101 项，用时 67.67 秒。测试前后均无 OpenCDC 进程。
