# macOS 重跑后恢复输出跨域审查

基线 `df051ea` 发布新结果时会选中 Output Ports 中首个符合筛选的条目。Cocoa 回归在当前选择之前插入并重新排列输出跨域，复现列表切换到另一条记录及另一豁免目标的问题。

macOS 用新旧结果中各自唯一且已验证的指纹恢复输出跨域。恢复时保留当前豁免筛选，详情和双击跳转使用新结果的约束位置。原条目缺失、指纹重复、指纹未验证或条目被筛选排除时，清除选中项并禁用豁免按钮。用户可以明确选择另一条可豁免的输出。首次显示一份结果沿用原有的首行选择。

## 回归验证

扩展 `gui.output_table`，覆盖输出重排、约束行变更、当前筛选保留、删除原条目、指纹歧义、验证失效及豁免导致条目被筛选排除。用例验证重新点击可用条目之后恢复豁免按钮。既有实际工程回归继续覆盖输出跨域分析、输出时序约束的导航和豁免。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

21 项定向 CTest、977 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与上一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两份包内应用均通过 Apple Silicon 架构核对、ad hoc 签名验证和 Cocoa 输出跨域重跑回归。两个包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --output-table-test 64
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/output-review-rerun-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/output-review-rerun-packages"
```
