# macOS Verilog 文件清单中的引号路径

`.f` 清单的源码、嵌套清单和 `+incdir` 路径支持双引号。路径外的反斜杠可转义空白，引号内的 `#`、`//` 和 `+` 按字面读取。宏中的双引号保留给 Verilog 预处理器。引号未闭合、`-f` 缺少路径等错误定位到发生错误的清单和行。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 配置启用编译警告即错误。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --file-list-refresh-test
```

- 用带空格的嵌套清单复现旧版 `PRJ-FILELIST`。新版读入两份 RTL、宏选中的头文件和两个时钟，报告一条跨域路径。
- 定向回归覆盖同一行的多个文件、双引号里的注释符和加号、Verilog 数值里的撇号、格式错误的行号及读失败后的重试。
- 对照本地 MultiBoot 文件清单工程，工程信息、展开、建域、CDC、RTL、诊断与严格验收和上版结果一致。
- 6 路并发全量回归通过 1,108 项，用时 44.19 秒。161 项桌面用例逐个执行。进程采样峰值为 1，测试结束后无残留 OpenCDC 进程。
