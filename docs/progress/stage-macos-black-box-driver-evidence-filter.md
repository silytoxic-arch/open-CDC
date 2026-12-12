# macOS 黑盒跳过连接的驱动证据筛选

**Skipped Connections → Black-box outputs** 可筛选完整或不完整的驱动证据。不完整包含仅确认部分驱动和完全无法确定驱动实例的记录。完整证据可以包含多个已归因实例。所有这些连接的 CDC 检查均因黑盒覆盖缺口而跳过。

证据筛选适用于全工程、指定驱动实例和时钟族；计数同时显示匹配条数及当前范围总数。同一时钟族在重跑时保留筛选，并以新一轮的连接索引和计数更新。打开 Report 的全工程黑盒输出链接或清除时钟族范围，会恢复查看全部证据。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 编译警告即错误。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 5
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --output-coverage-test "$fixture"
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --output-coverage-test "$fixture"
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
```

- 无窗口与原生回归均通过。共享总线夹具包含一条完整、一条部分归因和两条未归因记录，其中一条是受时序约束的输出。分别验证了实例叠加筛选、时钟族筛选、重跑刷新以及返回全工程。同步复测输出约束位置跳转。
- 全量串行 CTest 通过 1,101 项，用时 66.11 秒。测试前后均无 OpenCDC 进程。
