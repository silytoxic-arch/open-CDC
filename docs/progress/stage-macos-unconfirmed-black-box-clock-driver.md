# macOS 共用黑盒时钟的驱动提示

多个黑盒接到同一时钟信号时，**Clock Domains** 的 Source 列和时钟树卡片显示 **Black-box driver unconfirmed**。有一个共用信号时，双击 Source 列可打开它的声明。工具提示保留已确认实例与共用信号。时钟族和直接连接图的标题区按当前绘制范围统计存在未确认驱动的时钟。

矢量导出保留琥珀色提示，以及可打印的共用信号全名和已确认实例清单。HTML 的 Clocks 表和 JSON 的 `ambiguousBlackBoxSources` 也显示共用信号及源码位置。时钟域、时序约束、频率和 CDC 判定沿用原有模型。一个显式声明可以同时包含已确认和共用的来源，并保留声明的周期。

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3。Release 构建启用编译警告即错误。

```sh
cmake --build build --config Release --parallel 5
build/bin/opencdc_tests 'Shared black-box connections do not prove a driving instance'
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test \
  --screenshot "$preview" "$project"
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
```

- 基线的共用 PCIe 时钟仅有诊断，时钟表中没有驱动状态。候选的 HTML 和 JSON 记录 `top.usr` 及其声明，诊断、时序和 CDC 判定逐项一致。定向单元用例通过 92 项断言，覆盖两种实例顺序、别名去重、混合的时钟声明来源和保留的 12 ns 周期。
- 本地 MultiBoot 以及完整和省略 DDR 配置的 Nexys A7 工程，其时钟、CDC、RTL、诊断和严格验收与基线逐项一致。
- macOS Quick Look 渲染核对了窄幅 SVG 的琥珀色提示、独立的驱动计数和共用信号全名。最终本机 CTest 全部 1,101 项通过，用时 69.02 秒。测试结束后无残留 OpenCDC 进程。
