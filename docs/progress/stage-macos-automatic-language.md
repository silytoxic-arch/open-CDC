# macOS 工程自动选择 HDL 语言标准

新工程的 **Verilog standard** 默认为 **Automatic (from source files)**。加载已有工程时，省略 `language` 表示自动模式。展开后的任一 `.sv` 或 `.svh` 会选择 SystemVerilog 2017，其他情况使用 Verilog 2001。保存和另存保留自动模式或用户显式指定的标准。

自动模式会重新检查嵌套 `.f` 展开后的源文件。引入 SystemVerilog 后，立即开始的分析和之后的重新打开都会采用有效语言。工程浏览器及 JSON 报告显示本次分析实际使用的标准。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 配置启用编译警告即错误。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --file-list-refresh-test
```

- 8 项定向测试通过。覆盖嵌套清单的 `.v` → `.SV` → `.v`、显式 Verilog 2005 序列化、桌面已保存工程和新工程，以及使用 `always_ff` 的 SystemVerilog 分析。
- MultiBoot 改用 `.f` 及自动语言配置，与上一安装包逐项对比。工程信息、展开、时钟、CDC、诊断、RTL 和严格验收结果一致。
- 6 路并发全量回归通过 1,106 项，用时 44.56 秒。161 项桌面用例逐个执行。进程采样峰值为 1，结束后无残留进程。
