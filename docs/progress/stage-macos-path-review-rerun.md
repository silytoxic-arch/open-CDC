# macOS 重跑后恢复路径审查

基线 `85becda` 在重跑分析发布新结果时重置时钟筛选和路径选择。Cocoa 夹具在已审查路径之前插入一条跨域，改变路径编号并复现问题。

同一已加载工程重跑时，CDC Paths 按名称恢复时钟，按层次路径在新设计中查找实例，按发射时钟、捕获时钟和关系恢复有向时钟对。选中路径在新旧结果中均有唯一且已验证的指纹匹配，并通过恢复后的筛选时，才会恢复选中项及对应示意图。缺少匹配时选中筛选后的第一条可用路径。已删除的筛选目标会清除。新结果结束临时单路径审查，并以离开筛选前的路径作为恢复候选。工程配置更换和打开其他工程继续开启新的审查上下文。

## 回归验证

`gui.path_review_rerun` 使用真实的 Verilog 和 SDC 夹具，覆盖新增跨域导致路径重新编号、按新实例编号恢复、结束临时路径审查、有向时钟对保留、删除路径及实例、重命名时钟和重新打开工程。用例同时核对路径选择与示意图一致。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

14 项定向 CTest、977 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与上一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两份包内应用均通过 Apple Silicon 架构核对、ad hoc 签名验证和原生 Cocoa 重跑审查回归。两个包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --path-review-rerun-test
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/path-review-rerun-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/path-review-rerun-packages"
```
