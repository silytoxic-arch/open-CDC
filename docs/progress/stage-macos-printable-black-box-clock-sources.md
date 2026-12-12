# macOS 时钟图中的黑盒实例

Clock Tree 和 Direct connections 的时钟卡片显示直接驱动它的黑盒实例。只有一个实例时显示实例名，多个实例时显示数量。同一实例驱动多位总线只计一次。现有周期、寄存器数和 CDC 标记继续显示。

这两个视图导出的 SVG 在图下方按卡片上的时钟标签列出完整实例名和模块名。超长路径可换行，屏幕预览和打印均可阅读。Direct connections 的索引限于该图中实际显示的时钟。

## 本机验证

```sh
cmake --build "$build" --config Release --parallel 5
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error \
  -R '^gui\.(clock_topology|background_clock_svg_export|output_coverage)$'
QT_QPA_PLATFORM=offscreen "$gui" --clock-topology-test --screenshot "$preview"
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
```

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3。用例覆盖长实例名与转义字符、同一实例驱动多个物理位、多个实例、直接连接图的范围，以及实际分析产生的黑盒时钟。

最终构建复用已有 CLI 夹具完成 3 项定向测试，用时 1.34 秒。已用桌面预览核对卡片，并用 macOS 快速查看渲染两种 SVG，确认长实例名未被截断。无黑盒来源的基准时钟树和项目总览 SVG 与原版本逐字节一致。

全量串行 CTest 通过 1,100 项，用时 65.86 秒。

本地 arm64 应用通过严格签名校验。原生启动验证运行一次，窗口持续可见四秒后正常退出，结束时 OpenCDC 进程数为 0。
