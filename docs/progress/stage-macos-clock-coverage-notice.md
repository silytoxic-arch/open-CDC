# 时钟图覆盖提示

CDC 方向图可能没有违规或待复核路径，而工程仍存在未知模块、无时钟域来源或其他未检查连接。原先这些范围需要到其他视图查看，空方向图本身容易被理解为整个工程已检查。

本次在 macOS 时钟图的工具栏上方增加琥珀色提示。根据与严格验收一致的覆盖条目列出未支持 RTL、未解析寄存器、跳过的连接和切断的组合环数量。CDC 未执行时也会明确显示。提示使用工程级数量，切换时钟族、筛选条件和三种图模式不会把它隐藏。点击链接会打开现有报告。重新加载结果时更新计数，清空结果时清除提示。

此改动仅涉及桌面提示及导航，验收策略仍为 275。SVG 和离线报告继续使用已有覆盖信息，桌面提示本身没有加入导出的图。

本地环境为 macOS 15.3.1 arm64，Qt 6.10.3，部署目标 14.0。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release -R gui.clock_topology --output-on-failure
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot clock.png
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
```

专项测试覆盖 CDC 未执行、无覆盖缺口时隐藏、1 项未支持 RTL 与 3 项跳过来源、三种模式切换、报告请求转发及清空后状态。截图检查确认空方向图上方的提示、数量和报告链接可见，没有文字裁切。

全量 CTest 1,119 项全部通过，用时 46.86 秒。162 项桌面测试串行执行，进程采样峰值为 1，结束后无残留桌面测试进程。
