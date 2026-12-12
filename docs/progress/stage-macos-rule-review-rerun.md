# macOS 重跑后恢复规则违规审查

基线 `3bdc36e` 重跑分析后会重置 Rule Violations 的时钟筛选，并选择首个可见条目。在已选违规前新增同规则的跨域，原生 Cocoa 夹具复现了切换到另一条违规的问题。

同一已加载工程重跑后，Rule Violations 按名称恢复可用的时钟筛选。只有新旧跨域的已验证指纹各自唯一、同一规则在对应跨域中各出现一次，并且新条目通过当前筛选时，才恢复选择。原条目缺失、匹配不唯一或被当前筛选隐藏时，表格等待用户主动选择，豁免按钮保持禁用。首次打开工程沿用原有的首行选择。

## 回归验证

扩展 `gui.path_review_rerun`，用实际 Verilog 和 SDC 跨域验证新增路径重新编号后仍选中原来的 CDC-002 违规，保留时钟和规则筛选及合法豁免操作。移除跨域并重命名时钟后，列表保留其他可见违规，清除选中项和豁免操作。复制规则命中的结果单独验证歧义场景。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

15 项定向 CTest、977 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与上一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两份包内应用均通过 Apple Silicon 架构核对、ad hoc 签名验证和 Cocoa 违规重跑审查。两个包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --path-review-rerun-test
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/rule-review-rerun-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/rule-review-rerun-packages"
```
