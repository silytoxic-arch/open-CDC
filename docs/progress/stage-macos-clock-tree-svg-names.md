# macOS 时钟树 SVG 的完整名称

整族时钟树 SVG 将根时钟的长标题换行。直接连接 SVG 将所选时钟的长标题换行，并在图下方列出被缩写的直接源时钟和派生时钟。全名区用卡片上的短名对应完整名称。标题和全名保留为 SVG 文字，时序依据、CDC 计数和关系箭头仍随图导出。

## 本机验证

测试环境为 macOS 15.3.1、arm64、Apple Clang 17.0.0 和 Qt 6.10.3 Release。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 2
ctest --test-dir build -C Release -R '^gui\.clock_topology$' --output-on-failure --no-tests=error
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/macos/check-app-launch.sh /path/to/OpenCDC.app
```

- 时钟域图回归从实际 SVG 文字核对长根时钟标题、长所选时钟标题、被缩写的直接源时钟与并列派生时钟。验证所选时钟在标题与全名区之间去重。
- 本机 1093 项 CTest 全部通过。签名应用通过 Cam2DVI、Colorlight ECP5 以及混合判定和合成工程的 Cocoa 检查。
- Quick Look 预览核对了整族标题、所选时钟标题和并列派生时钟的全名区。标题、计数、图例和箭头均完整显示。八份 CDC 方向 SVG 和离线 HTML 回归样本与对应基线逐字节一致。
- 最终 Apple Silicon 包通过签名和冷启动检查。主窗口连续可见四秒，进程正常退出。随后复查为 0 个 OpenCDC 进程，临时 RAM 盘已卸载。
