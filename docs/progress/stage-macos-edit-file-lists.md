# macOS 工程编辑器保存 Verilog 文件清单

`Sources` 的打开对话框可以直接选择 `.f`。工程编辑器显示按编译顺序声明的文件和清单，工程浏览器继续显示实际展开的 RTL。保存和另存保留清单引用及工程显式设置，嵌套清单提供的包含目录和宏会在读取清单时生效。

保存新的或编辑过的工程时，先解析其清单。无法读取的嵌套清单返回 `PRJ-FILELIST`。写入之前，检查目标是否指向新清单引用的清单文件或 RTL 源码。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 配置启用编译警告即错误。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --file-list-refresh-test
```

- 定向测试覆盖新增和改存 `.f` 工程、跨目录另存、VHDL 库、嵌套清单的宏和包含目录、删除 `.f` 条目，以及写入目标保护。
- 将本地 MultiBoot 的源文件改用 `.f` 引用，与前一版应用对照。展开、时钟、CDC、诊断、RTL 和严格验收结果一致，两版的严格验收均返回退出码 5。
- 6 路并发全量回归通过 1,105 项，用时 44.36 秒。161 项桌面用例逐个执行。进程采样峰值为 1，退出后无残留进程。
