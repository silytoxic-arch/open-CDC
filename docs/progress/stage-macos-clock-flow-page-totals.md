# macOS 方向图分页计数

基线为 `87079e3`。多页 CDC Flows 在当前页的方向范围旁显示 **This page**，汇总该页所列方向的路径数。下一行的 **All matching directions** 汇总整个筛选范围。筛选后只剩一页时显示一组计数。当前页 SVG 和离线 HTML 中的每个 SVG 页面使用同一摘要。

## 本机构建与验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot clocks.png
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
qlmanage -t -s 900 -o . clocks-review-page.svg
```

定向用例分别验证首、尾页的违规与待复核路径数，两个页面的 HTML 摘要，重跑后方向换页，筛选结果缩减到一页，以及复核最多的方向排在隐藏违规更多的方向之前。

18 个违规方向的 HTML 首、尾页分别显示 16、2 条本页违规，各显示 18 条匹配违规。17 个待复核方向的末页显示 1 条本页待复核和 19 条匹配待复核。Quick Look 缩略图可读到两项计数和完整箭头。Colorlight 时钟树 SVG、单页全工程方向 SVG 和 CLI 二进制均与上一阶段逐字节一致。

完整 CTest 通过 1,093 项。包内原生 Cocoa 和 offscreen 生成的末页 SVG、双页 HTML 逐字节一致。DMG 完整性、应用本地临时签名和 arm64 架构均通过核对。通过 Launch Services 冷启动，两次相隔四秒观察到同一进程的主窗口。安装包的 SHA-256 为 `c559f0fa8cb7f5d00bbf9eb45ea44b00b87690116792e71061598251065166b9`。
