# macOS 时钟树搜索

基线为 `67224d1`。在 Clock Tree 中输入时钟名的一部分，从候选中选择，或对唯一匹配按 Return。精确匹配优先于片段匹配。同名时钟在候选中显示各自的编号，由用户选择。定位会打开对应时钟族，滚动并突出标出目标卡片，同时选中寄存器分组。SVG 保留该时钟卡片的加粗边框。

同一工程重跑后，会在可唯一识别时恢复所选时钟。打开工程时清除旧搜索和候选。

## 本机构建与验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot clocks.png
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向用例核对跨族查找、大小写、同名候选、歧义保护、结果清理，以及 24 个时钟的派生链尾部定位、SVG 边框和重跑。

合成用例从长派生链的全图缩放定位到末端时钟，卡片恢复到可读比例。Colorlight 板级工程的时钟树和全工程方向 SVG 与上一阶段逐字节一致，CLI 二进制亦通过逐字节对照。

完整 CTest 通过 1,093 项。包内原生 Cocoa 与 offscreen 生成的搜索焦点 SVG 逐字节一致。DMG 完整性、arm64 架构、应用本地临时签名与 SHA-256 通过核对。

直接通过 Launch Services 启动构建目录中的开发包，窗口检查超时。从已验证 DMG 同步到工作区新应用后，Launch Services 冷启动，两次相隔四秒观察到同一主窗口进程。安装包的 SHA-256 为 `13c9f63baebc0ed768e0c3aa930f19cc3d04159847a55b6b189f053c8a06e22d`。
