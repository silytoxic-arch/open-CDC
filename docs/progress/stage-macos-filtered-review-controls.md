# macOS 违规和豁免筛选后的复核操作

基线 `978a98b` 的 Cocoa 自测复现了两种情况。规则违规筛选后，旧详情或豁免按钮会保留。豁免筛选到零条时，表格仍可能保留隐藏的当前行或之前的编辑操作状态。

筛选时会保留仍可见的选中项。原项被筛掉后选中第一条可见结果。列表为空时清除当前行，违规详情显示没有匹配项，相关的豁免、编辑和删除按钮停用。恢复筛选结果后，违规页的两种豁免按钮继续按当前规则命中的豁免状态、指纹和时序例外决定可用性。豁免页的编辑和删除按钮作用于当前可见的豁免。

## 复现与回归

Cocoa 自测覆盖有结果和无结果的筛选、保留可见的原选择、取消筛选后的恢复。违规自测核对详情与两种豁免按钮。豁免自测核对编辑和删除的可用状态，并继续运行真实的豁免添加、编辑和删除流程。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。两项定向 Cocoa 自测与全部 948 项本机 CTest 均通过。应用版本为 0.96.1，Strict CDC 策略版本为 152。CLI 与通过 109 个真实工程配置对照的构建逐字节一致。

只读挂载 DMG，并完整解包 TGZ。两个包均通过 ARM64 架构、应用 ad hoc 签名和 SHA-256 校验。两个包内的 Cocoa 应用均通过违规和豁免筛选回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --smoke-test ../worktree/examples/smoke/smoke.ocdc.json
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --waive-test ../worktree/examples/cdc_advanced/cdc_advanced_waived.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/filtered-review-controls-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/filtered-review-controls-packages"
```
