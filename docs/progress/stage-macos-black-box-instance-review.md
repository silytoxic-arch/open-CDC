# macOS 按实例复核黑盒连接

在 **Skipped Connections → Unknown module boundaries** 选择一个实例的任意端口行，点击 **Review instance outputs**，即可查看有驱动证据的跳过连接。从 **Black-box outputs** 的 **Driving instance** 下拉框也能切换实例。多个黑盒分别驱动同一条聚合记录时，各自的筛选结果均包含该行。无已归因记录的实例显示独立的空状态。

筛选使用分析内部的实例身份。只归入已找到驱动证据的记录，无法确认任何驱动的记录仍列在 **All black boxes**。带约束的输出可继续双击约束列定位 SDC。Report 中的黑盒连接链接打开整个工程的黑盒连接。

## 本机验证

```sh
cmake --build "$build" --config Release --parallel 5
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error -R '^gui\.output_coverage$'
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
"$build/bin/opencdc" analyze "$project" --quiet --require-clean --json "$json" --html "$html"
```

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3。定向 CTest 通过 2 项，用时 19.92 秒，覆盖两个共享总线的黑盒、一个无连接黑盒、驱动不明的组合依赖以及带时序约束的输出。全量串行 CTest 通过 1,098 项，用时 66.98 秒。

用 23 个本地 MultiBoot 源文件复测。边界表覆盖 12 个实例，其中 8 个有驱动归因，对应 86 条归因记录。JSON 的 CDC 对象与上版一致，HTML 的黑盒边界与黑盒输出连接表逐字节一致。严格验收继续以退出码 5 标出覆盖缺口。

本地 arm64 应用通过严格签名校验。原生启动验证运行一次，窗口持续可见四秒后正常退出，结束时 OpenCDC 进程数为 0。
