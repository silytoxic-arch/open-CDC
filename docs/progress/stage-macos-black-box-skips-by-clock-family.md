# macOS 时钟族总览中的黑盒跳过项

Family Overview 的 **Black-box skips** 列与 SVG 总览显示已关联到采样时钟或输出参考时钟的黑盒跳过连接。一个寄存器的多个采样分支归入同一族时，该记录在该族计一次。分支属于不同族时，各族均显示该记录。没有已知目的时钟的记录可从完整的 Black-box outputs 查看。

双击计数或点击 **Review skips** 打开当前时钟族的跳过明细。明细保留寄存器的采样时钟和受约束输出的参考时钟，并可回到 **All black boxes**。状态筛选支持单独查看有黑盒跳过项的时钟族。CDC 违规、待核验和黑盒跳过项分别计数。

## 本机验证

```sh
cmake --build "$build" --config Release --parallel 5
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error \
  -R '^gui\.(clock_topology|background_clock_svg_export|output_coverage)$'
QT_QPA_PLATFORM=offscreen "$gui" --clock-topology-test --screenshot "$preview" "$project"
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
```

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3。最终构建复用既有 CLI 夹具通过 3 项定向测试，用时 1.35 秒。覆盖同族分支去重、跨族分支、无采样时钟的锁存器、带约束输出、筛选清除、明细导航和 SVG。

全量串行 CTest 通过 1,100 项，用时 66.62 秒。用 23 个本地 MultiBoot 源文件复测，桌面总览和导出的 SVG 均在 `clk` 行显示 86 条黑盒跳过连接，与逐条核对采样时钟的结果一致。用 macOS 快速查看核对了该 SVG 的排版。无相应跳过项的基准总览 SVG 与上版逐字节一致。

本地 arm64 应用通过严格签名校验。原生启动验证运行一次，窗口持续可见四秒后正常退出，结束时 OpenCDC 进程数为 0。
