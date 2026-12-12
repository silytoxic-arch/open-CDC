# macOS 多方向 SVG 的完整时钟名称

基线 `3668aca` 中，普通多方向 SVG 的完整端点名称只出现在提示文字里。静态预览和打印时，图上只能看到卡片短名。两个 DDR 风格长名称的合成用例复现了这一差异。

桌面方向 SVG 和离线 HTML 报告的方向页都在页脚绘制本页已缩写的完整时钟名，同一时钟只列一次。页脚使用卡片上的短名对应全名，长名称继续以 SVG 文字换行保存。离线索引保存单方向或双向对比图时，仍只列其箭头涉及的时钟。

## 本机验证

合成用例覆盖两页上的三个长名称。其中一个时钟只出现在第二页，用来验证页脚范围。浏览器核对跨页对比、单方向下载、第二页的单独下载和全名字形边界。

在 macOS 15.3.1 arm64 上使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.10.3 构建 Release。6 项定向 CTest 通过。Cam2DVI 夹具使用固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`。全工程方向图的首个 SVG 页列出 DDR 通道 0 至 3 的四个完整时钟名，各出现一次。与先前样本相比，本页显示的 16 个方向、端点及发现计数一致。

Quick Look 预览核对了该页的计数、箭头和完整页脚。合成用例的两方向 SVG 也通过了浏览器的静态显示检查。

全量 CTest 串行通过 1,094 项，耗时 76.19 秒。签名应用冷启动后主窗口连续可见四秒，测试实例随后正常退出。发布包通过 arm64 架构和严格签名校验，检查结束时无 OpenCDC 进程。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 3
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot preview.png
cmake --build build --config Release --target opencdc-macos-app-checked
```
