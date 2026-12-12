# macOS 层次树的 CDC 实例筛选

从层次树打开 CDC Paths 时，筛选器依据分析结果的源端和目的端实例及其父级关系匹配路径。一个路径可以从源端、目的端或任一端点的父实例打开。合并的异步复位路径记录全部目的端实例所需的节点索引，列表和报告继续使用同一条路径和既有的成员名称摘要。

桌面端显示可清除的实例筛选按钮。时钟、状态、同步器和文本控件可以进一步缩小结果。严格验收的阻断项筛选暂时覆盖实例范围，清除阻断项后恢复该范围。从其他面板跳到一条当前被隐藏的路径时，应用清除冲突的筛选并定位该行。

## 复现与回归

基线 `71c050a` 采用不区分大小写的全文查询。回归工程同时包含 `u_rx` 和 `U_RX`，基线在为 `u_rx` 显示路径时返回了另一实例的路径。工程还包含源实例 `u_tx` 及 20 个生成实例，所有接收实例使用同一异步复位。GUI 自测逐行核对可见路径 ID、隐藏路径导航、清除实例筛选及成组复位成员的记录。

成组复位的成员索引同时用于目的端豁免匹配。既有回归继续核对全组豁免、单一成员选择和报告摘要以外的成员。

回归工程在两版 CLI 中都得到 23 条路径。其中一条是包含 22 个目的寄存器的异步复位路径，成员名称摘要显示 8 项。两版的 CDC 数据、时钟分析、严格验收和退出码一致。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。939 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略版本为 152。

与基线对照运行 109 个 SystemVerilog 和 VHDL 工程配置。退出码、诊断、展开、RTL、时钟、CDC 数据、严格验收和建议约束均一致。

只读挂载 DMG 并完整解包 TGZ，两个包均通过 arm64、应用 ad hoc 签名和 SHA-256 校验。两种包内的 Cocoa 桌面版均通过实例筛选回归，CLI 通过验收、工程导入和豁免回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --smoke-test ../worktree/tests/reference/instance-filter/project.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/instance-cdc-filter-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/instance-cdc-filter-packages"
```
