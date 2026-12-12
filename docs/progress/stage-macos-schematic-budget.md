# macOS 示意图路径上限

基线 `de4dedd` 先收集全部同步器成员和同一目的引脚的路径，再应用示意图上限。对于包含 4,096 条路径的 Gray 组，每张默认示意图仍要先枚举全组。默认图最多绘制 24 条路径。

构建器现在按同一顺序接收候选。先保留当前路径和结构成员，再检查相同目的引脚的路径。发现第一条无法加入的不同路径时结束收集并标记截断。恰好容纳全部成员时仍检查同引脚的其他路径。

## 回归与性能

`gui.schematic_budget` 验证参考工程的 8 条和 256 条 Gray 组，覆盖零条、一条、恰好容纳和截断的边界。Qt 无关的示意图单元测试也验证结构已达到上限时，同一引脚中被省略的另一条路径仍会触发截断。

将参考工程中较大的 Gray 组扩为 64 位、每位 64 个同步链，得到 4,096 条成员路径。两版各交替运行五次，每次测试构建 160 张图。计时包含路径选择和图模型构建。布局和 SVG 渲染单独校验。

两版的构建耗时中位数分别为 60.676 ms 和 10.510 ms。本机样例减少约 83%。针对不同路径上限渲染的四张 SVG 的合并 SHA-256 在所有轮次一致。`cefb24dfc1802aefa92894c477524918acc96eb71098cebcc236f5254dd7e39c`

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

14 项定向 CTest、986 项完整 CTest 和原生 Cocoa 自测均通过。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 Apple Silicon 架构、应用 ad hoc 签名和 SHA-256 校验。包内应用通过原生 Cocoa 截断测试，并在 4,096 条路径样例上得到相同的 SVG 校验值。包内 CLI 的 `cdc_advanced` 样例导出 16 张 SVG，逐张与既有参考一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --schematic-budget-test ../worktree/tests/reference/structure-paths/project.ocdc.json
bench=$(mktemp -d)
fixture=../worktree/tests/reference/structure-paths
cp "$fixture/clocks.sdc" "$fixture/project.ocdc.json" "$bench/"
sed -e 's/\[255:0\] wide_out/[4095:0] wide_out/' -e 's/\.COPIES(4)/.COPIES(64)/' \
  "$fixture/design.v" > "$bench/design.v"
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --schematic-budget-test "$bench/project.ocdc.json"
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/schematic-budget-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/schematic-budget-packages"
```
