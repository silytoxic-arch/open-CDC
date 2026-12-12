# macOS 离线方向索引的单方向 SVG

离线 CDC 报告的方向索引为每个方向提供 **Save SVG**。下载文件包括所选方向的箭头和计数、原报告的范围与筛选，以及被缩写的完整时钟名。双向对比和单方向导出在报告中复用同一份时钟全名，名称按实际包含的端点写入下载文件。

## 本机验证

测试环境为 macOS 15.3.1、arm64、Apple Clang 17.0.0 和 Qt 6.10.3 Release。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 2
ctest --test-dir build -C Release -R '^gui\.clock_topology$' --output-on-failure --no-tests=error
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/macos/check-app-launch.sh /path/to/OpenCDC.app
```

- 时钟域图回归覆盖两页方向索引、没有反向结果的方向、无时钟复位输入，以及同一个长时钟名在不同方向中的复用。
- 本机 1093 项 CTest 全部通过。签名应用通过合成、混合判定、Cam2DVI 和 Colorlight ECP5 的 Cocoa 检查。
- 用 Chrome 从索引实际下载第二页的单向结果和一对可双向对比结果中的一个方向。逐项核对单箭头、完整时钟名、违规计数和原报告筛选。跨页双向对比和它的下载一并通过回归。
- 用 Quick Look 预览了浏览器下载的单箭头 SVG。Apple Silicon 应用签名验证、冷启动和退出正常，随后复查为 0 个 OpenCDC 进程。
