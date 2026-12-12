# macOS 时钟树聚焦 CDC 发现

完成 CDC 分析后，**CDC findings only** 只绘制涉及违规或待复核路径的时钟以及它们的上游源时钟链。图和 SVG 标明当前为发现视图，时序待验证与 CDC 待复核使用各自的计数。直接连接视图继续显示所选时钟的所有直接邻居，从直接连接返回时恢复发现视图。通过搜索或路径链接定位被折叠的时钟时，应用恢复整族图并高亮目标。

## 本机验证

测试环境为 macOS 15.3.1、arm64、Apple Clang 17.0.0 和 Qt 6.10.3 Release。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 2
ctest --test-dir build -C Release -R '^gui\.clock_topology$' --output-on-failure --no-tests=error
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/macos/check-app-launch.sh /path/to/OpenCDC.app
```

- 合成时钟树覆盖含待复核路径的派生时钟、两级源时钟链、已豁免的同族分支及保留全部直接邻居的局部图。验证隐藏时钟的搜索定位、重新分析后发现清空的状态，以及 SVG 的过滤范围。
- 1093 项 macOS CTest 全部通过。签名应用通过合成、混合判定、Cam2DVI 和 Colorlight ECP5 的 Cocoa 检查。六份 CDC 方向 SVG 和离线 HTML 与对应基线逐字节一致。
- Quick Look 预览确认过滤后的三张卡片、源时钟箭头、时序待验证数量和 CDC 待复核数量均完整显示。Apple Silicon 应用通过冷启动检查，正常退出后复查为 0 个 OpenCDC 进程。
