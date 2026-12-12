# macOS 时钟局部图保留家族筛选

基线 `bc05c50` 中，从 **CDC findings only** 进入 **Direct connections** 后，双击无 CDC 发现的相邻时钟会将家族筛选切回 **All clocks**。返回按钮也随之改变，家族 SVG 开始包含整个家族。合成工程的 `gui.clock_topology` 自测复现了该问题。

局部图可以选择家族筛选之外的直接邻居，家族卡片和家族 SVG 继续使用原筛选。重跑后只要能匹配所选时钟，局部图及其 SVG 就仍可用。如果该家族已无匹配的发现，返回家族图时显示空结果提示，家族 SVG 暂不可用。

## 本机验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.10.3 构建 Release。8 项定向 CTest 通过。回归核对局部图邻居导航、寄存器分组选中项、家族 SVG 的筛选、重跑后保留局部图、所有发现解决后的 SVG，以及返回后的空图提示。

全量 CTest 串行通过 1,094 项，耗时 75.32 秒。签名应用的主窗口连续可见四秒，冷启动测试实例随后正常退出。发布包通过 arm64 架构与严格签名校验，检查结束时无 OpenCDC 进程。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 3
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app-checked
```
