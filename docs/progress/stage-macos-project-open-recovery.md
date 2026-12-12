# macOS 工程打开失败与恢复

基线 `775bd37` 在 Finder 文件打开事件加载缺失 HDL 的工程后，状态栏显示分析结束以及零条 CDC 路径。用户先前隐藏消息面板时，缺失文件的错误留在面板里。离屏回归通过同一个应用实例复现此情况。

分析在生成 CDC 结果前停止时，macOS 状态栏明确显示这一状态。消息面板自动显示并选中第一个错误。当前消息筛选使该错误不可见时，清空筛选以定位它。分析报告保留各阶段及诊断。

打开损坏的工程清单时，保留先前已发布的工程和分析结果，并在状态栏和报告中注明。状态栏按纯文本显示文件名，消息面板选中包含清单路径的解析错误。接着打开有效工程会重新发布分析结果并清除提示。

## 本机验证

环境为 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3 和 Release 配置，启用编译警告即错误。

```sh
export LC_ALL=en_US.UTF-8
cmake --build build --config Release --target opencdc-gui --parallel 3
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error -R '^gui\.(project_file_open|project_drop|project_save_dialog|background_reload|close_analysis|recent_projects|message_search)$'
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
OPENCDC_MACOS_STAGING_ROOT="$workspace" cmake --build build --config Release --target opencdc-macos-app-checked
```

离屏回归先隐藏消息面板，再投递缺失 HDL 工程的文件打开事件。应用显示停止状态并选中带完整 Unicode 路径的 `FE-FILE-NOT-FOUND`。随后成功分析有效工程，收到损坏清单后保留这一份结果并选中 `PRJ-PARSE`。损坏清单文件名包含尖括号，状态栏以纯文本呈现文件名。最后打开另一份有效工程并核对提示已清除。

针对性 CTest 串行通过 9 项，含 Strict CDC 和 Gowin 夹具，用时 25.14 秒。全量 CTest 串行通过 1097 项，用时 77.95 秒。使用系统临时目录的两份有效工程进行签名包原生检查。同一个 arm64 进程通过 Launch Services 冷启动分析 `.ocdc`，随后分析 `.ocdc.json`，主窗口连续可见四秒后正常退出。签名校验通过，检查结束后无 OpenCDC 进程。
