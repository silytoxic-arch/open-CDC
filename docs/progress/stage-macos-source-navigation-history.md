# macOS 源码导航历史

基线 `d38e954` 从一个有效诊断位置跳到已删除的文件时，会以错误文本替换当前源码。阅读者需要再次从报告或诊断列表找到原位置。

macOS 的 **Go** 菜单提供 **Previous Source Location**（⌘[）和 **Next Source Location**（⌘]），保留当前工程最近 100 个成功跳转位置。同一位置的连续跳转共享一条记录，回退后打开新位置会替换前进分支。打开失效位置时状态栏会报告路径，已有源码继续可读。历史导航会跳过无法读取的文件。重开内容已修改的文件时，旧行号失效，窗格显示当前文件内容。

分析刷新发现当前文件被删除时，窗格会显示错误，仍可按后退返回其他位置。打开新工程会清空源码历史。

## 回归验证

定向用例核对同文件不同位置、含中文和特殊字符的跨文件跳转、重复跳转、前进分支替换、删除历史文件和修改文件后的旧锚点处理。另验证当前文件被删除后的刷新与回退、100 条上限和工程切换。既有测试覆盖分析取消重试、源码查找和 CDC 路径来源定位。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

8 项定向 CTest、Cocoa 源码历史自测和 961 项完整 CTest 均通过。CLI 与已通过 109 个真实工程配置对照的上阶段归档逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个 Apple Silicon 包均通过应用 ad hoc 签名和 SHA-256 校验，包内 Cocoa 应用通过源码导航历史回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" \
    --source-history-test "$PWD/../worktree/examples/smoke/smoke.ocdc.json"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/source-history-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/source-history-packages"
```
