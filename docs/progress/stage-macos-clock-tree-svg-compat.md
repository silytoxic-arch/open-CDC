# macOS 时钟树 SVG 预览

基线为 `d96dcc7`。Quick Look 生成缩略图时，固定尺寸的 SVG 可能裁切右侧分支或底部时钟。导出文件现在同时限制视口宽度和高度，按比例容纳整张图。SVG 保留原始尺寸、坐标范围、文本和矢量连线，可按原坐标导入。

## 验证

使用 Quick Look 的 600 像素缩略图做对照。在 2525 × 365 宽图上检查右侧标记，在 530 × 2445 长图上检查底部标记，并检查 530 × 242 小图及 1530 × 1530 方图。基线宽图和长图会丢边缘标记，应用视口限制后的四张图都保留了全部标记。

时钟树专项测试检查原始 SVG 尺寸与视口限制，并验证适配全图后导出的 24 级时钟链仍包含最后一级和 23 个箭头。

从桌面应用导出的示例时钟族和 Colorlight 时钟族在 Quick Look 中均显示最右侧分支。示例 SVG 在 600 像素宽的 Chrome 视窗内显示全部五个时钟及图例。已有 SVG 可通过重新导出应用这一设置。

## 本机构建

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot clock-tree.png
qlmanage -t -s 900 -o preview clock-tree.svg
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

完整 CTest 通过 1,093 项。CLI 二进制与已验证的上一阶段逐字节一致。

DMG 通过完整性、应用签名及 arm64 架构校验。包内 Cocoa 导出的示例 SVG 与本机测试导出逐字节一致。Colorlight SVG 在规范化临时原语目录后逐字节一致。通过 Launch Services 冷启动新安装的应用，两次观察到同一进程的可见窗口。

本地安装包 `OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `14b8f097f01c6cd50b568bcb04257f98275b66d820124f8bf0a8b07a1657ac2d`。
