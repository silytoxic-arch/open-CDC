# 从时钟域面板查看分析错误

macOS 的 Clock Domains 在未生成时钟分析结果时显示首个错误代码，悬停可看完整诊断。点击 **Review errors** 会打开 Messages，列出本次分析的错误和致命错误，并选中第一条。使用 **Back to message filters** 可恢复原来的搜索、严重级别与消息选择。没有错误诊断的中止结果提供打开 Report 分析阶段的入口。有效结果替换旧结果时会移除旧链接和提示。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 配置启用编译警告即错误。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 5
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --project-file-open-test "$project"
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --project-file-open-test "$project"
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
```

- 原生与 offscreen 工程复测均通过。工程包含缺失的 HDL 文件，路径带中文和空格。验证了诊断代码、提示全文、消息面板关闭后的重新打开、搜索恢复，以及打开有效工程后的清理。
- 完整 CTest 共 1,101 项通过，用时 66.48 秒。串行验证前后均无 OpenCDC 进程。
