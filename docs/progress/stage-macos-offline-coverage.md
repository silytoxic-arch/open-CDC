# 离线方向报告的覆盖信息

独立 SVG 已包含工程级覆盖提示，离线 HTML 的分页图和浏览器生成的图仍可能丢失这部分信息。本次在报告顶部增加覆盖摘要，并对每一页复用独立 SVG 的提示。缺口使用导出任务捕获的分析结果计算。

浏览器拼接单方向或双向图时，在时钟名索引之后复制同一提示，按新内容高度调整位置和画布。下载的 SVG 同样保留该提示。数量明确标为整个工程的范围，筛选方向不会缩小这些数量。打印时每页 SVG 的提示仍可见。没有覆盖缺口的报告不增加提示。分析规则和验收策略 275 没有变化。

## 本地验证

macOS 15.3.1 arm64，Qt 6.10.3，部署目标 14.0。

```sh
cmake --build build --config Release --parallel 6
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot <directory>/test.png
node tools/qa/check-offline-coverage.cjs <directory>
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
```

浏览器检查需要可用的 Playwright 和 Chromium。可通过 OPENCDC_PLAYWRIGHT_MODULE 指定模块路径，通过 OPENCDC_CHROME 指定浏览器。本机使用现有 Playwright 1.63.0-alpha-2026-08-31 和 Chrome 158，没有安装新依赖。

- C++ 自测生成完整范围报告和含 1 项未支持 RTL 的两页报告，确认前者没有提示，后者有一份顶部摘要及两份图内提示。
- 在本地浏览器打开报告，验证分页图、双向对比和下载的两个 SVG。每个下载包含一份提示，双向图保留两个箭头，单方向图保留一个箭头。实际图形包围框位于扩展后的画布内。
- 验证窄视口、原尺寸切换、搜索与状态筛选、打印模式，以及无缺口对照报告。未检测到浏览器脚本错误。
- 检查双向对比截图，箭头、覆盖摘要和画布边界均完整可见。

此前桌面目录文件访问的偶发超时尚未确认根因，本次没有修改该流程。

全量 CTest 1,119 项全部通过，用时 48.52 秒。162 项桌面测试串行运行，采样进程峰值为 1，结束后无残留桌面测试进程。
