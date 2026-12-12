# 从 CDC 路径回查时钟依据

基线为 `7fa0292`。路径详情中的发起和接收时钟链接可打开其所在的 Clock Tree 时钟族，高亮对应时钟，并定位到寄存器分组。路径详情中的时钟对关系链接可打开 Relations 的对应方向。路径级时钟判定及例外保持原有显示，切换这些视图会保留当前路径和路径过滤范围。

时钟通过当前分析的标识定位，路径上的边沿文字仍保留。无发起时钟的异步复位路径保留接收时钟链接。切换路径后，旧详情中的链接失效。

## 定向验证

混合判定用例同时包含 A → b 的异步路径和关系未知路径。从路径进入 Relations 会定位到 A → b，即使矩阵原先选中了 b → A。发起和接收时钟分属不同的时钟族，两个链接分别切换到对应时钟族并高亮时钟。用异步复位示例覆盖无发起域的情况。

## 本机构建

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。本地二进制声明最低 macOS 15.0。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

完整 CTest 通过 1,092 项。挂载最终 DMG 后，在 Cocoa 界面复测路径回查矩阵、时钟族定位和旧路径链接失效。Colorlight 的 CLI 分析 JSON 在去除运行时间字段后与上一阶段逐项一致。

本地安装包 `OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `3f608e2e516c77b2b55b77849da628ce78c49f3649bb2c89760054a5a3e0c091`。
