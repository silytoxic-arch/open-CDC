# macOS 层次树的 CDC 目的端统计

层次树沿实际的 RTL 实例父级汇总 CDC 路径。异步复位路径的代表寄存器及其余接收寄存器均参与统计。一个路径即使作用于同一子树中的多个目的端，在该子树的路径列和问题列中也各最多计一次。问题列沿用违规和潜在风险的判定。

## 复现与回归

基线 `6ab8209` 只按摘要里的代表寄存器累计复位路径。增强后的 Cocoa 回归在 `top.U_RX` 观察到 1 条路径和 1 项问题，期望均为 2。工程有 22 个接收实例，两个接收实例共享同一个嵌套父级。回归逐行核对两列，覆盖仅发送的实例、名称大小写不同的接收实例、报告摘要以外的复位成员、共同父级去重以及顶层总数。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。939 项本机 CTest 全部通过。CLI 二进制与基线逐字节一致。软件版本为 0.96.1，Strict CDC 策略版本为 152。

在同一台机器上用 340,000 级流水线样例交错运行两版 Cocoa 自测各三次。界面就绪时间中位数为 4.162 s 和 4.137 s，峰值 RSS 中位数为 3347.8 MB 和 3343.5 MB。该样例有一个 CDC 路径。另运行 `soc_100k`，Cocoa 自测通过并报告 17,788 条路径。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 arm64、应用 ad hoc 签名及 SHA-256 校验，包内 Cocoa 应用通过实例统计和导航回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --smoke-test ../worktree/tests/reference/instance-filter/project.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa /usr/bin/time -l build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --smoke-test hierarchy-model-repro/pipe_1m/bench.ocdc.json
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --smoke-test ../../bench/soc_100k/bench.ocdc.json
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/hierarchy-destination-counts-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/hierarchy-destination-counts-packages"
```
