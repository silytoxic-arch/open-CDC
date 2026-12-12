# macOS 分析结果发布前的取消

在基线 `83b96a3` 加入回归后，等待分析线程完成，同时让 GUI 线程暂缓接收结果。此时 Cancel 仍可点击。点击后，基线仍发布此次结果并替换上一份报告，`gui.cancellation` 因此失败。

macOS 控制器在接收结果后、发出完成信号前检查取消令牌。后台已经计算完成时，控制器也会发布取消状态。此前显示的报告、Strict CDC 判定和源码定位都保留。已完成的后台结果从 Qt future 中移出，随本次取消丢弃。下一次正常重跑可发布新报告，并刷新源码。

## 回归验证

使用 `examples/smoke` 和临时源码验证首次取消、运行中取消、后台完成后取消、正常重跑，以及源码被外部替换或删除后的行为。回归用线程池等待保证取消请求发生在后台完成与界面发布之间。

在 macOS 15.3.1 arm64 上使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.10.3 构建 Release，启用警告即错误。修复后通过 6 项定向回归，覆盖取消、后台重载、项目拖入、配置与厂商项目刷新及 CDC 路径重跑。

本机腾出测试空间后，串行运行全部 1,094 项 CTest，耗时 76.22 秒，全部通过。打包目标启动一个签名后待发布的应用实例，确认主窗口持续可见四秒并正常退出。发布后的本地应用通过 arm64 架构及严格签名校验，检查结束时无 OpenCDC 进程。临时腾挪的历史性能报告逐字节恢复。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 2
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app-checked
```
