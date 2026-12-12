# macOS 时钟关系复核

基线为 `9af30af`。Relations 为发起端与接收端提供时钟名查找，支持输入部分名称。选中时钟对后，矩阵滚动并高亮对应单元格。直接选择矩阵单元格也会更新两个字段。交换按钮切换矩阵中的发起与接收方向。

关系依据使用分析结果中对应方向的关系与原因。方向不同或依据不同时分别列出。两侧结果和依据一致时合并为一条双向提示。时钟树右键菜单可以打开主时钟到派生时钟的关系，或单独设置发起端、接收端。矩阵仍使用延迟取值的模型，两个查找框共享同一份时钟名模型。

定向测试涵盖名称片段匹配、800 时钟矩阵中的远端定位、方向交换、矩阵控件联动、无效查找恢复、时钟树右键跳转和工程切换后清空选择。单向异步例外与反向未知的依据分别显示。

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。本地二进制声明最低 macOS 15.0。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-matrix-test 800
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

完整 CTest 通过 1,091 项。本机 2,000 时钟的查找、单元格定位与方向交换用例通过。挂载最终 DMG 后，包内 Cocoa 通过 800 时钟的查找及双向关系用例，另复测时钟树右键和 Colorlight SVG 导出。Colorlight CLI 分析的 JSON 去除时间字段后与上一阶段一致，严格验收返回 5。

本地安装包 `OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `e841467769d7dbdf2225d2e3ea8637a4f13cabe3cf173cf28adf18f21b70d45e`。
