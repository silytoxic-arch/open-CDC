# macOS 工程源文件列表

`Sources` 的文件名列自动扩展到最多 300 个逻辑像素，右侧目录保持可见。用户仍可拖动分隔线。项目内的目录相对于清单所在位置显示，外部文件显示其所在目录。选中任一行后，横跨列表下方的 `Full path` 栏提供可选择和复制的完整路径。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 配置启用编译警告即错误。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --edit-test "$project" --screenshot "$preview"
```

- 工程编辑用例覆盖同名文件、超长名称、工程外文件、移除、调整顺序和 VHDL library。保存重开后核对路径与顺序。
- 原生 Cocoa 截图核对了两个 `shared.v` 的目录区分、超长名称的省略和完整路径栏可用宽度。示例项目保存重开后分析出 1 条 CDC 路径。
- 6 路并发全量回归通过 1,103 项，用时 44.94 秒。161 项桌面测试按照调度日志逐个执行。进程采样峰值为 1，结束后无 OpenCDC 测试进程。
