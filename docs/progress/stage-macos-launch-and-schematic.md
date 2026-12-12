# macOS 启动与 CDC 原理图

## 桌面启动

基线 `a503729` 的 Qt 6.8.3 在 Codex 的受限进程中无法读取 `hw.optional.neon`，在进入 OpenCDC 主函数前由 `qDetectCpuFeatures` 触发 SIGABRT。受限进程的 CPU 查询返回权限错误，同一台机器的普通进程返回 1。通过 Launch Services 启动原包能显示窗口，现已用 Qt 6.10.3 重建本地包。该版本在 Apple Silicon 上使用编译器提供的 NEON 特性。 [Qt 6.8.3 源码](https://github.com/qt/qtbase/blob/v6.8.3/src/corelib/global/qsimd.cpp#L125-L136) · [Qt 6.10.3 源码](https://github.com/qt/qtbase/blob/v6.10.3/src/corelib/global/qsimd.cpp#L143-L172)

macOS 构建脚本允许通过 `OPENCDC_QT_PREFIX` 选择独立 SDK。更换 Qt 路径或版本后会重建生成的元对象代码。Qt 6.10.3 的文件列表 GUI 用例使用规范化的临时目录路径，以便在 macOS 的目录别名下比较同一文件。

## CDC 原理图

桌面图和 SVG 依次显示发起时钟、接收时钟、路径判定、方向性时钟关系及同步验证状态。例如异步 FIFO 的选中数据路径标记为 `Safe` 和 `Protocol unverified`。发起端和接收端带文本标签，所选路径采用高对比描边，其他关联路径保留为浅色线条。长连接水平通过节点列，在列间转弯，以免被无关节点框遮住。SVG 使用独立箭头形状，合并到同一份 HTML 时各图仍保留自己的箭头颜色。

用 `cdc_advanced.ocdc.json` 核验桌面窗口、16 份独立 SVG 和 HTML 中的 16 张图，并用 macOS 快速查看渲染异步 FIFO 的 SVG。另核验异步 FIFO、违规路径、路径切换及 PNG 输出。对照同一策略 267 的基线后，`cdc_advanced`、Colorlight 和虚拟时钟歧义用例的 JSON 与严格验收退出状态一致。

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3、arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。本地二进制声明最低 macOS 15.0。实际启动验证在 macOS 15.3.1 上完成。

```sh
cmake -S <source> -B build -U 'Qt6*' -U MACDEPLOYQT_EXECUTABLE -DCMAKE_PREFIX_PATH=<Qt-6.10.3-SDK>
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
opencdc analyze cdc_advanced.ocdc.json --schematic-dir schematics --html report.html
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
open -a <installed-OpenCDC.app>
```

完整 CTest 通过 1,090 项，原理图专项用例通过 2,905 项断言。最终 DMG 通过完整性、签名与 arm64 架构检查。原生桌面通过 Launch Services 冷启动，观察到可见窗口。安装副本还在受限进程的 offscreen 平台完成 GUI 示例分析、视图切换和导出，桌面使用原生 Cocoa 平台。

本地安装包 `OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `372b8268a22366507b4c264453940e27a26b93cecb076171a0a8f4a3616c7cff`。
