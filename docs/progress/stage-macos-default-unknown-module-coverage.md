# macOS 默认分析未知模块之外的设计

新建工程和省略 `options.unknownModules` 的既有工程默认按黑盒处理未定义模块。显式保存的 `error` 继续在发现未知模块时停止。厂商原语明确拒绝的参数配置和无效的 Gowin IP 配置仍然是分析错误。

桌面 Report 的 **View unknown module coverage** 打开 **Skipped Connections → Unknown module boundaries**，列出实例层级、模块、端口、可见连接和源码行。同一份边界证据进入 HTML 报告和 JSON 的 `cdc.skippedConnections.unknownModuleBoundaries`。可识别但缺少源时钟的下游依赖继续列在跳过连接中。黑盒内部路径和穿过黑盒的依赖无法枚举，严格 CDC 检查仍报告覆盖缺口。

## 本机验证

```sh
cmake --build "$build" --config Release --parallel 5
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
"$build/bin/opencdc" analyze "$project" --quiet --require-clean --json "$json" --html "$html"
cmake --build "$build" --config Release --target opencdc-macos-app
codesign --verify --deep --strict "$app"
```

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，Release 配置启用编译警告即错误。全量串行 CTest 通过 1,098 项，用时 103.42 秒。桌面测试验证新增报告入口、黑盒端口记录及双击跳转到实例的源码位置。安装包烟雾测试通过，发布后的应用通过 arm64 和严格签名校验。发布期间原先运行的桌面实例保持打开，进程清单前后一致。

一份 23 个源文件的本地工程按默认策略识别 1 个时钟和 247 个寄存器，报告列出 12 个黑盒实例、9 种模块、108 条边界记录和 86 条来自黑盒输出的下游跳过连接。该工程的严格检查返回退出码 5，确认解析成功且覆盖不足时仍不能通过严格验收。
