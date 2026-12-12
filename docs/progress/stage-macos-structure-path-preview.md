# macOS 同步器成员路径预览

基线 `ba684c3` 把同步器的所有成员链接都嵌入每一条成员的路径详情。参考工程包含两个 Gray 同步器组，有 8 条和 256 条成员路径。原生 Cocoa 回归在 256 条组的详情中实际读到了 256 个路径链接。

macOS 路径详情现在预览前 8 条成员的链接。更多成员通过 **View all … structure paths** 打开。表格复用报告中的结构审查流程，按分析结果中的完整成员 ID 筛选。当前选中项和示意图继续可见，切换成员后仍可以返回之前的筛选和选择。

## 回归

`gui.structure_path_preview` 分析 Verilog 参考工程，再读取 Qt 实际生成的详情表格。测试覆盖 8 条边界组的逐条跳转、256 条组的详情预览和精确成员集合。它还检查保持选中项、恢复先前筛选、拒绝其他结构的链接，以及切换工程后忽略旧链接。预览大小是详情渲染的约束，完整列表取自分析结果。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

9 项定向 CTest、984 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与上一阶段本地 TGZ 中的二进制逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 Apple Silicon 架构、应用 ad hoc 签名和 SHA-256 校验，并使用包内应用通过原生 Cocoa 成员预览及完整结构审查回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --structure-path-preview-test ../worktree/tests/reference/structure-paths/project.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/structure-path-preview-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/structure-path-preview-packages"
```
