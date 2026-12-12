# macOS 后台重读工程

基线 `53126e0` 的 Cocoa 自测把分析线程池占满后触发 **Run**。新清单仍在按钮的同步处理过程中生效，界面在返回事件循环前已经发出分析启动信号。清单解析和厂商工程重新导入当时都在界面线程执行。

现在 Run 先把重读交给后台任务。窗口在等待时显示 **Reloading project**，并允许浏览仍保留的结果。报告、示意图和豁免写入在这段时间继续暂停。成功重读后，应用先在界面线程确认工程配置和结果来源，再启动分析。重读失败时，Messages 显示导入诊断并清除旧报告。

取消排队中的重读会跳过读取。读取已经开始时，后台任务会等当前加载器调用返回，再丢弃其结果并结束本次重跑。关闭请求复用同一取消流程，待后台任务退出再关闭窗口。

## 回归验证

`gui.background_reload` 暂时占用线程池，核对点击 Run 后界面仍能处理排队事件。用例测试重读期间导出受限、取消后继续查看原结果、重试时使用新清单，以及关闭请求等待后台任务退出。既有清单、嵌套文件清单和厂商工程用例核对重读成功与失败后的实际分析状态。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

14 项定向 CTest、965 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与前一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个 Apple Silicon 包均通过应用 ad hoc 签名和 SHA-256 校验。包内 Cocoa 应用通过后台重读、取消、关闭和重试回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" \
    --background-reload-test "$PWD/../worktree/examples/smoke/smoke.ocdc.json"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/background-reload-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/background-reload-packages"
```
