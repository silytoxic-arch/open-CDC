# 时钟周期过滤与跨域可见性

基线为本地提交 `e2aa141`，OpenCDC 0.96.1、Strict CDC 策略 49。复现工程中，主时钟 A 以两种极性到达生成时钟 G 的来源。报告将 G 和其派生时钟 H 的 10 ns 与 20 ns 标为名义周期，但 `get_clocks -filter {PERIOD >= 10}` 仍会匹配二者。由此产生的互斥组令 A 到 G、H、E 的三条路径从报告中消失。基线因波形警告已经阻断严格验收。

策略 50 让建域后解析的时钟过滤器和最大延时表达式共用周期验证。周期必须为有限正值，且不能来自主时钟关系未验证的生成链。过滤比较将名义周期视为未知，比较或取反均无法据此确认匹配。用明确的名称条件仍可选中时钟。时钟报告保留名义周期及其来源。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，915 项 CTest 全部通过。数值比较及取反原先各隐藏三条路径，修复后均报告三条未知关系的路径。假路径案例中，A 到 G 和 H 不再因不可靠的筛选结果被归为异步，三条关系均为未知。名称分支确认命中时仍应用互斥组。已验证的级联周期继续参与筛选。
- 用基线安装包和新构建分别运行 SystemVerilog 与 VHDL 工程语料的 109 个固定配置。除策略版本号外，时钟、CDC、诊断与严格验收结果均一致。未驱动依赖诊断总计 2,857 条。
- arm64 DMG 与 tar.gz 均通过 SHA-256 校验，DMG 的 ad hoc 签名和原生 Cocoa 应用通过验证。两个包内 CLI 对四个回归案例生成一致的报告。Gowin Cam2DVI 默认 60 Hz 整板的报告与基线一致，共解析 20 个时钟和 7,006 个寄存器。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/verified-clock-period-filters-packages"
```
