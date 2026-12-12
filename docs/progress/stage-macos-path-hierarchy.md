# macOS CDC 路径端点导航

在基线 `79b5a48` 的复现工程中，设计同时包含 `top.u_rx`、`top.U_RX`、嵌套实例和成组异步复位。从 CDC 路径详情可以打开源码，但需要在 Design Hierarchy 里另行找到相应的实例。基线 Cocoa 自测在查找端点入口时失败。

**Show in Hierarchy** 使用分析端点的实例身份，重新打开 Design Hierarchy，展开祖先并选中对应行。路径选择、当前筛选和示意图继续保留。成组复位覆盖多个实例时，**Choose destination instance…** 提供所有目的实例的列表，同一实例只显示一次。列表支持按字面筛选，最终选择按完整层次路径和大小写定位。打开列表后若分析结果或当前路径发生变化，本次选择会失效。

## 回归验证

复用 `tests/reference/instance-filter`。源端导航定位到 `top.u_tx`，目的端分别核对仅大小写不同的两个实例和位于折叠分支内的 `top.pair.right`。关闭层次窗格后触发详情里的实际链接，确认窗格重新打开并展开对应分支，且 CDC 路径选择和示意图保留。回归另选一个被成组复位详情预览省略的实例，验证搜索无匹配时按钮禁用、匹配后可定位，以及无效链接或已清除的详情保持原层次选择。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。6 项定向 CTest 和 Cocoa 端点导航自测通过。

953 项完整 CTest 全部通过。CLI 与已对照 109 个真实工程配置的构建逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两种本机包均通过 arm64 架构、应用 ad hoc 签名和 SHA-256 校验，并通过包内 Cocoa 应用的层次端点导航和既有审查流程回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" \
    --path-hierarchy-test "$PWD/../worktree/tests/reference/instance-filter/project.ocdc.json"
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/path-hierarchy-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/path-hierarchy-packages"
```
