# macOS 诊断搜索

基线 `83f6d92` 的 Messages 面板只有 Strict CDC 提供的诊断筛选。在原生 Cocoa 回归中打开现有的 `exception_edge_missing` 工程时，面板缺少搜索和严重级别控件。

**Search messages** 对诊断代码、消息正文、备注和源文件路径执行不区分大小写的字面搜索。严重级别可与文字条件同时使用。筛选保留分析诊断与桌面操作诊断的原始顺序。所选记录仍可见时保留选择，列表为空时禁用源码动作。

Strict CDC 的 **View messages** 临时显示计入该阻断项的分析诊断。连续打开不同阻断项后，**Back to message filters** 仍可恢复最初的文字、严重级别和选择。没有人工筛选时，**Show all messages** 保留审查中选择的诊断。同一工程重跑后保留人工条件并清除旧选择。切换工程会清除搜索，打开、保存或导出等操作失败时会清除筛选并选中错误。

## 验证

`gui.message_search` 使用现有的 `exception_edge_missing` 工程。测试覆盖不区分大小写的代码查找、严重级别组合、空筛选、SDC 行跳转、连续阻断项审查、重跑和项目打开失败。`gui.message_model` 核对 Unicode 备注、路径、诊断顺序和追加的桌面操作诊断。

两个原生 Cocoa 用例通过，定向 CTest 100 项通过，完整 CTest 991 项通过。Release 命令行二进制与上一阶段 TGZ 内的 `opencdc` 逐字节一致。

## 本地构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

从只读挂载的 DMG 和解压的 TGZ 分别启动原生 Cocoa 应用，两个包均通过诊断搜索回归、arm64 架构、临时签名及 SHA-256 校验。首次包内验收写报告时磁盘空间不足，清理本轮打包暂存后使用原包复验。两个包的命令行程序分别通过完整 Strict CDC CLI 验收，其中 TGZ 的命令行程序单独解出后运行，以减少验证所需的临时空间。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --message-model-test
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --message-search-test build/tests/strict_cdc_check/exception_edge_missing.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/message-search-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/message-search-packages"
```
