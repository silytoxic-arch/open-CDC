# macOS CDC 方向选择与完整端点

在 CDC Flows 单击箭头或端点卡片会高亮这一方向，并启用所选方向的 SVG 导出。图下方显示该方向在当前状态筛选下的计数，以及可复制的完整时钟名。超出区域宽度的文本会换行并可滚动查看。拖动仍用于平移，双击仍打开相应的 CDC 路径。详情随选择展开，清除选择或切回时钟树后收起。

## 本机验证

测试环境为 macOS 15.3.1、arm64、Apple Clang 17.0.0 和 Qt 6.10.3 Release。

```sh
cmake --build build --config Release --parallel 3
ctest --test-dir build -C Release -R '^gui\.clock_topology$' --output-on-failure --no-tests=error
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/macos/check-app-launch.sh /path/to/OpenCDC.app
```

- 时钟域图回归用同后缀的 DDR 时钟名验证单击、高亮、完整端点文本、待复核计数和单方向 SVG 操作。模拟拖动后释放，验证它不会选中方向。
- 路径复核用例覆盖双击和路径详情跳转、窄面板和重跑后的方向定位。
- 完整 CTest 共 1093 项，全部通过。安装和 Strict CDC 的临时文件写入 RAM 磁盘，验证后恢复原测试目录。
- 签名后的 Cocoa 应用通过合成方向、混合判定、Cam2DVI 和 Colorlight ECP5 测试。六份 SVG 与离线 HTML 样本与上一版逐字节一致。
- 最终 Apple Silicon 应用通过冷启动检查。1918 × 928 的主窗口连续可见四秒，测试实例正常退出，复查为 0 个 OpenCDC 进程。
