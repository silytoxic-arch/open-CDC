# 从时钟树复核黑盒来源

在 Clock Tree 或直接连接视图选择带黑盒来源的时钟，**Review source** 会打开已确认实例的未知模块边界。存在与时钟信号一致的端口行时定位该行，否则定位实例的首个边界行。实例和模块名称、源码位置均须匹配；同一组信息对应不同实例时，回到原始实例声明。多个来源可从菜单选取。

驱动未确认的共享时钟打开信号声明，保留归因状态。已确认来源的 CDC 检查结论仍以本次分析结果为准。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 构建使用编译警告即错误。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --output-coverage-test "$fixture"
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
```

- Cocoa 与 offscreen 的时钟树、输出覆盖检查均通过。覆盖多个黑盒来源的菜单选择、Verilog 实例的时钟边界、VHDL 组件 `generated_clk` 端口、常规时钟不出现旧操作，以及共享 PCIe 时钟的声明跳转。
- 全量 CTest 串行通过 1,101 项，用时 67.00 秒。测试前后均无 OpenCDC 进程。
