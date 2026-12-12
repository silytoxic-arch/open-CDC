# macOS 时钟树按 CDC 状态聚焦

时钟树可以选择 **All clocks**、**CDC findings only**、**Violations only** 和 **Review only**。状态筛选保留涉及匹配路径的时钟和其源时钟链。家族计数、卡片徽标、路径复核和家族 SVG 使用同一筛选。**Direct connections** 显示直接邻居和所选时钟的全部发现。返回家族视图时继续使用原筛选。

## 本机验证

测试环境为 macOS 15.3.1、arm64、Apple Clang 17.0.0 和 Qt 6.10.3 Release。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 2
ctest --test-dir build -C Release -R '^gui\.clock_topology$' --output-on-failure --no-tests=error
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/macos/check-app-launch.sh /path/to/OpenCDC.app
```

- 合成工程在同一时钟族混合违规、待复核、无时钟复位和保留的源时钟。分别核对两种状态下的分支、SVG 徽标、路径 ID 和重新分析后的筛选。切到直接连接图时检查该图的完整发现，以及从其菜单导出的家族图的筛选。
- 本机 1093 项 CTest 全部通过。签名应用通过合成、混合判定、Cam2DVI 和 Colorlight ECP5 的 Cocoa 检查。六份 CDC 方向 SVG 和离线 HTML 样本与对应基线逐字节一致。
- Quick Look 核对了仅违规和仅待复核两张 SVG 的标题、计数和保留分支。Apple Silicon 应用冷启动正常，测试退出后复查为 0 个 OpenCDC 进程。
