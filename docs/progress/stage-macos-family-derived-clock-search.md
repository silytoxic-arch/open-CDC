# macOS 总览中的派生时钟搜索

Family Overview 的查找匹配根时钟和派生时钟的名称，名称匹配忽略大小写，状态条件继续按整个时钟族筛选。每个匹配的时钟族保留一行。多个时钟匹配时，优先显示完整名称匹配，其次是根时钟，再按分析模型中的时钟顺序取首项，旁边标出该族的其他匹配数。

用搜索框回车、表格回车或打开按钮可定位代表时钟并突出显示其源链。时序和 CDC 操作继续按时钟族打开。按名称筛选后的 SVG 在对应时钟族下列出匹配时钟；长名称自动换行。

## 本机验证

```sh
cmake --build "$build" --config Release --parallel 5
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error \
  -R '^gui\.(clock_topology|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen "$gui" --clock-topology-test --screenshot "$preview"
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
```

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3。桌面测试覆盖从精确派生时钟名称定位、同族多个匹配、清空搜索后恢复列宽、长名称与 XML 特殊字符导出，以及背景 SVG 导出。

两项定向测试通过，用时 1.11 秒。全量串行 CTest 通过 1,098 项，用时 66.93 秒。在 1,150 像素宽预览中核对匹配列与右侧时序计数，用 macOS 快速查看检查了长名称 SVG 的换行。原完整工程总览、仅时钟总览和时序清单的 SVG 与基线逐字节一致。

本地 arm64 应用通过严格签名校验。原生启动验证运行一次，窗口持续可见四秒后正常退出，结束时 OpenCDC 进程数为 0。
