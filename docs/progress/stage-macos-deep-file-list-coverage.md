# 深层 Verilog 文件清单的覆盖

旧版在嵌套 `.f` 超过 32 层时静默跳过深层清单。新版逐个读取清单文件并在内存中保存展开位置，处理完嵌套清单后继续父清单。每次读取只打开一份清单，循环引用和重复引用仍按同一个文件处理。无法读取的深层清单会返回 `PRJ-FILELIST`，修复后可重新分析。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 配置启用编译警告即错误。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --file-list-refresh-test
```

- 96 层的复现工程只约束外层模块时，旧版报告 0 条路径并通过严格检查。新版读到深层模块并检出 1 条跨域路径，严格检查返回退出码 5。在完整约束的复现工程中，将文件描述符上限设为 48，仍可读取两份 RTL、归域三个寄存器并定位 `TX` 至 `RX` 的跨域路径。
- 回归覆盖清单内部的源文件与宏顺序、循环引用、深层文件缺失与重试。macOS 桌面用例通过 40 层清单验证保存重开、重跑更新、清单别名保护与源码定位。
- MultiBoot 的项目、展开、时钟、CDC、诊断、RTL 和严格验收与前一版一致。
- 6 路并发全量回归通过 1,109 项，用时 48.05 秒。161 项桌面用例逐个执行，进程采样峰值为 1，测试结束后无残留 OpenCDC 进程。
