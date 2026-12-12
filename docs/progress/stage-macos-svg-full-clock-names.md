# macOS 独立 SVG 的完整时钟名

单方向 SVG 和桌面双向对比 SVG 在图下方显示全名区。单方向按发起或接收端标注。双向对比使用卡片上的短名对应全名，同一时钟只列一次。完整名称以 SVG 文字保存，过长的名称按可用宽度换行，适合在 Quick Look 和报告中直接阅读。

## 本机验证

测试环境为 macOS 15.3.1、arm64、Apple Clang 17.0.0 和 Qt 6.10.3 Release。

```sh
cmake --build build --config Release --parallel 3
ctest --test-dir build -C Release -R '^gui\.clock_topology$' --output-on-failure --no-tests=error
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/macos/check-app-launch.sh /path/to/OpenCDC.app
```

- 时钟域图回归从 SVG 读取实际绘制的文字，核对单方向的完整端点，以及双向对比中复用的时钟。用例包含多行长名称与需要 XML 转义的字符。
- 1093 项 CTest 全部通过。
- 用 macOS Quick Look 渲染单方向和双向对比 SVG，核对缩写与全名的对应关系、换行、端点角色及待复核计数。
- 已签名的 Cocoa 应用通过合成方向、混合判定、Cam2DVI 和 Colorlight ECP5 测试。包内生成的两份长名称 SVG 与 Quick Look 验证样本逐字节一致。六份常规 SVG 和离线 HTML 样本与上一版逐字节一致。
- 打包及原生验证的临时画面写入 RAM 盘，验证后卸载并还原测试目录。
- 最终包冷启动时主窗口连续可见四秒。测试实例正常退出，随后复查为 0 个 OpenCDC 进程。
