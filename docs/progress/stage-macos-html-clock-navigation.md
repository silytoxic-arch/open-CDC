# HTML 跳过连接的时钟定位

导出的 HTML 在 Capture clock 和 Reference clock 列中提供报告内部链接。寄存器有多个已知采样时钟时逐个链接，保留各自边沿和建域提示。定时输出只有在参考时钟名称能唯一对应时钟表时才提供链接。未解析时钟仍显示状态。时钟表的派生时钟行也可继续跳到主时钟。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 配置启用编译警告即错误。

```sh
cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
"$cli" analyze "$project" --quiet --json "$json" --html "$html"
```

- 两项报告定向测试通过，覆盖双采样时钟、两种边沿、未解析时钟、同名时钟的参考链接保护及派生时钟主时钟链接。
- MultiBoot 报告的 86 个采样时钟链接具有唯一且对应正确的时钟表目标。双采样时钟工程的两条采样链接及一条定时输出参考链接均通过核对。JSON 分析数据仍与前一版本记录一致。
- CLI 验收中原先直接匹配时钟纯文本的两项检查改为核对边沿、链接和时钟目标行。对应 CLI 夹具通过，Cocoa 的桌面覆盖跳转也通过复测。
- 全量 CTest 串行通过 1,102 项，用时 66.49 秒。测试前后均无 OpenCDC 进程。
