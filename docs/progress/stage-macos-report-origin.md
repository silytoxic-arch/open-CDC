# 离线报告的分析来源

离线方向报告和浏览器下载的图可能来自不同工程或不同轮次。原先图中的时钟名和筛选条件不足以直接识别分析来源。

本次在报告顶部显示工程名、配置的顶层、分析开始时间和 OpenCDC 版本。该信息在打印时保留。单方向和双向对比的 SVG 下载将同一信息加入可换行的可见标题区。没有显式顶层时显示 Inferred，没有分析时间时显示 Time unavailable。时间来自结果的 ISO-8601 值，导出时间不会冒充分析时间。新增字段不包含工程的绝对路径。

导出任务捕获不可变结果，之后切换当前工程或结果不会改写待保存报告的来源。特殊字符经过 HTML 或 SVG 文本转义。分析规则、验收策略 276 和项目格式没有变化。

## 本机验证

macOS 15.3.1 arm64，Qt 6.10.3，部署目标 14.0。

```sh
cmake --build build --config Release --parallel 6
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot <directory>/test.png
node tools/qa/check-offline-coverage.cjs <directory>
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
```

自测在捕获报告后切换结果，检查原工程名 Board <A> & Rev 1、顶层 bridge_top 和固定时间仍出现在报告中，特殊字符正确转义。无时间的对照报告明确显示缺失时间。

本地浏览器验证报告来源以及两类 SVG 下载中的工程名和时间，沿用覆盖提示、方向箭头数量、画布边界、窄视口、原尺寸、筛选和打印检查。没有发现脚本错误。截图检查确认来源行可见且没有裁切。

此改动仅涉及离线方向报告及其中的下载。桌面独立导出的其他图沿用现有标题和覆盖信息。桌面目录访问偶发超时的根因仍未确认。

全量 CTest 1,121 项全部通过，用时 48.52 秒。163 项桌面测试串行运行，采样进程峰值为 1，结束后无残留桌面测试进程。
