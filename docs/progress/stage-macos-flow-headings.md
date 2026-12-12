# macOS CDC 方向图固定列标题

原先的 Launch 和 Capture 标题画在 CDC Flows 图内。较长的方向页向下滚动时，标题随第一行移出视口。现在桌面方向图使用和直接连接图相同的固定标题栏。列标题随缩放和横向移动对齐时钟卡片，空结果和全族时钟树没有方向标题。整页 SVG、单方向 SVG 和离线报告继续将标题画进矢量图。

从路径详情跳到窄面板的方向图时，原视图的滚动条可能还占着空间。宽度适配使用当前视口约束，让高亮方向在切换时完整显示。

## 本机验证

测试环境为 macOS 15.3.1、arm64、Apple Clang 17.0.0 和 Qt 6.10.3 Release。

```sh
cmake --build build --config Release --parallel 3
ctest --test-dir build -C Release -R '^gui\.clock_topology$' --output-on-failure --no-tests=error
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/macos/check-app-launch.sh /path/to/OpenCDC.app
```

- 时钟域图回归覆盖窄窗口中的 16 行方向页、纵向滚动到两端、缩放和横向滚动、方向定位、空结果及退出方向图。
- 路径复核回归覆盖重跑分析后通过路径详情链接定位完整方向，以及保留当前缩放和位置。
- 完整 CTest 共 1093 项，全部通过。安装和 Strict CDC 测试的临时文件写入 RAM 磁盘。
- 用已签名的 Cocoa 应用检查合成方向页与真实 Cam2DVI、Colorlight ECP5 工程。单方向 SVG、双向对比 SVG、项目方向 SVG 和离线 HTML 共六份样本，与上一版逐字节一致。
- 本地 Apple Silicon 应用通过严格签名验证和冷启动检查。1918 × 928 的主窗口连续可见四秒，测试实例正常退出，随后复查到 0 个 OpenCDC 进程。
