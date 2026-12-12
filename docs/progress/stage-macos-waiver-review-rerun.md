# macOS 重跑后恢复豁免审查

基线 `0ca9155` 发布新的分析结果时会选中 Waivers 中首个可见条目。在 CDC Advanced 工程的临时豁免文件中，插入一条定义并移动当前豁免的行，原生 Cocoa 回归复现了切换到另一豁免的问题。

macOS 根据当前可见的豁免 ID、解析后的实际文件路径和完整 JSON 定义恢复选中项。原记录重新排列时，双击打开新的源码位置。若定义变化、消失或不符合当前状态筛选，清除选中项并禁用编辑和删除。明确选中新条目后，编辑器使用新分析读到的定义。首次加载结果沿用首行选择。

## 回归验证

`gui.waiver_review_rerun` 使用实际工程和临时 JSON 文件，验证移动定义、保留 Active 筛选、打开变更后的行号以及手动重新选择。测试只修改定义的 `comment` 字段，验证完整定义比较。随后删除原记录，并确认其他可见豁免没有成为默认编辑或删除目标。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

16 项定向 CTest、978 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与上一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两份包内应用均通过 Apple Silicon 架构核对、ad hoc 签名验证及 Cocoa 豁免重跑回归。两个包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --waiver-review-rerun-test ../worktree/examples/cdc_advanced/cdc_advanced.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/waiver-review-rerun-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/waiver-review-rerun-packages"
```
