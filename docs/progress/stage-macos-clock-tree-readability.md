# macOS 时钟域图与约束复核

基线为 `787448b`。Clock Tree 在摘要中显示当前时钟族的时钟数、待复核数及寄存器归属数。项目中有待复核时钟时，**Next review** 先定位当前族的待复核时钟，再跨时钟族继续。根时钟、派生时钟和待复核时钟使用不同的卡片样式。连接在列间汇合并沿箭头指向派生时钟，待复核分支用虚线和状态文字标记。

大图打开时保留可读缩放并定位到根时钟，可拖动查看其他分支。**Fit all** 适配整个时钟族。长名称在卡片上可占两行，悬停说明保留全名。导出的 SVG 共用桌面图的卡片和连线布局，加入摘要和图例，并保留完整名称、时序状态和可用的来源依据。

Relations 按发起和接收方向展示可定位的源位置。共享关系复用约束源位置，逐方向的例外保存各自的证据。点选文件名和行号会打开原始约束。独立时钟等没有直接声明的判定可以查看文字依据。

## 定向验证

- 合成时钟族覆盖分支汇合、长名称换行、待复核周期、虚拟时钟、循环主时钟、跨族复核跳转及 SVG 导出。
- 24 级合成链验证默认视图可读、根时钟可见、适配全图后末端时钟可见。用实际 Colorlight 工程复测五时钟分支。
- 用方向性 XDC 示例分别打开正向 `set_false_path` 第 6 行和反向 `create_generated_clock` 第 2 行，切换单元格后旧链接失效。

## 本机构建

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。二进制声明最低 macOS 15.0。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot clock-tree.png
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-relation-source-test build/tests/strict_cdc_check/directional_forward.ocdc.json
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

完整 CTest 通过 1,093 项。以 Strict CDC 策略 267 对比 110 个真实工程配置，去除运行耗时字段后，JSON、诊断顺序、建议 SDC 与退出状态逐项一致。

安装包通过 DMG 完整性、应用签名和 arm64 架构校验。Cocoa 复测 Colorlight、待复核分支和双向约束跳转。Chrome 渲染独立 SVG 覆盖最右侧时钟与箭头，Finder 的 Quick Look 缩略图会截取宽图。桌面安装副本通过 Launch Services 冷启动，两次观察到同一进程的可见窗口。

本地安装包 `OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `bdfe1e0485a5732706a414bb8db3d2f373e43f8a0a0862ed6e468b3dc3005e67`。
