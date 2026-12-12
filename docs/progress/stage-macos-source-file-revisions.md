# macOS 源码导航与文件版本

基线 `50aa47d` 的源码导航把已显示文件当作仍可用。记录同一个文件的两个行号后，在窗口外替换该文件，再按后退会使用旧缓冲并高亮旧行。原生 Cocoa 回归复现了这个问题。

macOS 现在会核对磁盘上的路径、文件身份、大小和纳秒级修改及状态变更时间。已显示文件的这些信息一致时复用文本。文件变化后，从磁盘重读并在读取前后核对版本。历史位置只在内容摘要吻合时恢复已保存的高亮。内容变化时显示最新文本，并在状态栏说明旧位置已失效。已删除文件上的历史位置会跳过，直接跳转失败时保留当前显示。

直接跳转采用调用方传入的行号。编辑工程源码后，重新分析可更新报告中的源码行号。

## 回归验证

扩展 `gui.source_history`，覆盖显示中的文件被替换为相同内容和不同内容、在同一 inode 上以相同大小写入并恢复修改时间，以及显示中的文件被删除。用例检查历史前进和后退、读出最新内容、清除旧高亮、状态说明和保留可用历史。既有用例继续覆盖中文文件名、跨文件导航、历史上限及工程切换。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

11 项定向 CTest、973 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与上一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个包内的 Apple Silicon 应用均通过 ad hoc 签名验证和 Cocoa 源码历史回归。两个包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --source-history-test ../worktree/examples/smoke/smoke.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/source-revisions-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/source-revisions-packages"
```
