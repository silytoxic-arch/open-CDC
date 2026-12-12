# macOS 黑盒输出的跳过连接

桌面 Report 新增入口，直接打开 Skipped Connections 的 **Black-box outputs** 视图。清单包含来自黑盒输出并因缺少源时钟而跳过的寄存器、锁存器和带时序约束的输出连接。双击相应列可查看原有的源位置、目标位置或时序约束。

HTML 报告为黑盒输出单独列出跳过的存储连接和带约束的输出。未知模块的边界表可跳到这两类有记录的连接。完整跳过连接列表继续包含全部来源，现有 JSON 可按 `sourceKind` 查询。

## 本机验证

```sh
cmake --build "$build" --config Release --parallel 5
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error -R '^gui\.output_coverage$'
"$build/bin/opencdc" analyze "$project" --quiet --require-clean --json "$json" --html "$html"
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
```

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，Release 构建启用编译警告即错误。定向 CTest 通过 2 项，用时 21.50 秒，包含 CLI 验收夹具和桌面覆盖入口。用例验证寄存器目标和带约束输出均能在黑盒范围找到，普通未约束输入仍列在完整清单下。双击跳转分别核对了寄存器源码行和输出约束行。

用 23 个本地 MultiBoot 源文件组装临时工程复跑，HTML 黑盒存储连接表的 86 行与 JSON 的黑盒来源记录数一致。该工程缺少带约束的黑盒输出记录，因此没有生成对应的空白表。严格 CDC 仍返回退出码 5。

全量 CTest 串行通过 1,098 项，用时 64.71 秒。本地 arm64 应用通过严格签名校验。原生启动验证只运行一次，窗口持续可见四秒后正常退出，结束时 OpenCDC 进程数为 0。
