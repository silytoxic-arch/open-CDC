# macOS 路径跳转与筛选恢复

基线 `fa8cc0d` 打开被筛选隐藏的违规路径时会清除不兼容的筛选。在 CDC Advanced 工程中，先按目的寄存器筛选，再从 Rule Violations 打开列表外的路径，即可复现审查上下文丢失。

macOS 对筛选之外的直接跳转临时显示目标路径。路径详情和示意图跟随该目标，违规表的源码跳转使用同一条路径。继续打开另一条关联路径时，保留第一次离开筛选时的上下文。选择 `Back to filtered paths` 恢复原筛选和选中项。可恢复的筛选包括名称等手动条件、实例、时钟对及 Strict CDC 路径阻断项。返回空列表时清除详情和示意图。更换分析结果时结束临时审查。

## 回归验证

`gui.path_filter_return` 打开实际的 CDC Advanced 工程。用例验证筛选之外的违规直达对应源码，关联路径跳转只发布指定选中项，返回恢复筛选行顺序和原选中项，空的 Strict CDC 范围清除示意图，以及工程切换清除临时路径。既有时钟对和实例回归同时验证各自的筛选恢复。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

15 项定向 CTest 通过。完成打包后对最终编译的 macOS 二进制复跑 976 项 CTest，全部通过。

只读挂载 DMG 并完整解包 TGZ。两份包内应用均通过 Apple Silicon 架构核对、ad hoc 签名验证和 Cocoa 路径筛选恢复回归。两个包均通过 SHA-256 校验。CLI 二进制与上一阶段的本地 TGZ 逐字节一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --path-filter-return-test ../worktree/examples/cdc_advanced/cdc_advanced.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/path-filter-return-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/path-filter-return-packages"
```
