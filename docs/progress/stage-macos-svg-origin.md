# 桌面独立时钟 SVG 的分析来源

离线报告及其下载已携带分析来源，桌面直接导出的图仍需同步。本次在共用 SVG 导出入口使用捕获结果的工程名、配置顶层、分析开始时间和工具版本，显示在图下方。

无覆盖缺口时使用中性的来源栏。有覆盖缺口时将来源加在原有琥珀色警示之后。文本按图宽换行，画布自动增加高度，原图坐标保持不动。工程名中的特殊字符以矢量文字转义，不会成为标记。没有配置顶层或分析时间时分别显示 Inferred、Time unavailable。新增内容不包含工程的绝对路径。

桌面直接导出的时钟树、选中时钟、方向图、族概览及其他共用导出入口均使用此逻辑。离线 HTML 和浏览器下载继续使用已有来源格式。分析、验收策略 276 和项目格式没有改变。

## 本机验证

macOS 15.3.1 arm64，Qt 6.10.3，部署目标 14.0。

```sh
cmake --build build --config Release --parallel 6
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot test.png
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
```

专项测试解析导出的 XML，验证来源文字存在、基线位于画布内、完整工程没有覆盖警示、有缺口时保留一份警示。测试工程名 SVG <A> & Round 1、顶层 bridge_svg 和固定时间正确还原。时钟树、选中时钟、族概览及方向图均通过检查。

使用 Quick Look 渲染完整工程和覆盖缺口的族概览图，来源栏及警示文字没有裁切。离线报告的浏览器脚本继续通过来源、覆盖、两类下载、画布边界、筛选与打印验证。

此前桌面目录文件访问偶发超时仍未查明根因，本次没有修改文件访问流程。

全量 CTest 共 1,121 项，全部通过，用时 48.20 秒。163 项桌面测试串行运行，采样进程峰值为 1，结束后无残留桌面测试进程。
