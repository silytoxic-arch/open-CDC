# macOS CDC Flows 键盘复核

方向图画布获得焦点后，上下方向键在当前筛选结果中逐条选择，可跨页浏览。Home 和 End 跳到筛选结果的首尾，Return 打开所选方向的路径。键盘选择沿用鼠标选择的高亮、完整端点详情和单方向 SVG 操作。跨页时保留手动缩放与横向位置，纵向滚动到新的选择。

## 本机验证

测试环境为 macOS 15.3.1、arm64、Apple Clang 17.0.0 和 Qt 6.10.3 Release。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 2
ctest --test-dir build -C Release -R '^gui\.clock_topology$' --output-on-failure --no-tests=error
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/macos/check-app-launch.sh /path/to/OpenCDC.app
```

- 用两页共 18 条方向验证前后跨页、首尾边界、窄面板中的滚动、手动缩放和横向位置。再用仅待复核筛选验证 Return 打开对应发现，并检查搜索框和带修饰键的输入。
- 完整 CTest 共 1093 项，全部通过。签名应用通过合成、混合判定、Cam2DVI 和 Colorlight ECP5 的 Cocoa 检查。六份 SVG 和离线 HTML 样本与对应基线逐字节一致。
- 最终 Apple Silicon 应用通过签名和冷启动检查。主窗口连续可见四秒，测试实例正常退出，随后复查为 0 个 OpenCDC 进程。
