# macOS 源码查找

基线 `bcf0265` 可以从工程树、诊断和 CDC 详情跳到源码行。在同一文件里追踪信号的其他用法时，源码窗格缺少文本查找操作。

**Edit → Find in Source…**（⌘F）在已打开的源码上方显示查找栏。Return 向下查找，Shift+Return 向上查找，到达文件边界时循环。默认忽略大小写，可用 **Match case** 切换。匹配使用文件里的字面文本，能直接查找带下标的引用和非 ASCII 注释。没有匹配时保留当前源码选择与诊断行标记。切换文件会清除上次的查找反馈，并保留搜索词。

## 回归验证

自测使用临时 SystemVerilog 文件验证键盘和菜单入口、正反向匹配、首尾循环、大小写、字面括号、中文注释、无匹配提示及切换文件后的查询。关闭搜索会将焦点返回源码，清除当前文件时搜索栏会关闭。Cocoa 测试窗口处在后台时通过菜单和控件触发相同操作，并检查窗口保存的焦点。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

8 项定向 CTest、Cocoa 源码查找自测与 951 项完整 CTest 全部通过。CLI 与已对照 109 个真实工程配置的构建逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个本地包均通过 arm64 架构、应用 ad hoc 签名和 SHA-256 校验，包内 Cocoa 应用均通过源码查找及工程历史回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" --source-search-test
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/source-search-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/source-search-packages"
```
