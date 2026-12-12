# macOS 时钟复核刷新

基线为 `7671200`。重跑同一工程时保留 CDC Flows 的范围、搜索和状态筛选。当前复核方向在新结果中重新定位，方向重新排序时会回到该方向所在页。当前页超出新结果范围时回到最后一个有效页。Clock Tree 的时钟和 Relations 的方向也会在身份唯一时重新定位。重跑完成时，正在查看的时钟复核面板保持可见。

方向中的时钟按名称、来源名和种类重认。路径列表从新结果按该方向和状态重新筛选。原先选中的路径有唯一已验证指纹时重新定位，匹配有歧义或该方向已无符合状态的路径时返回原有路径筛选。打开工程会清除上一个工程的复核状态。

## 定向验证

- 合成用例交换两个时钟的 ID，并插入使方向排名变化的新路径，核对刷新后的页、方向、全部匹配路径和原选中路径。覆盖时钟有歧义及路径违规消失后的返回行为。
- 使用 `endpoint_evidence_split_mixed` 从 Analysis → Run 实际重跑，复核搜索、状态、Relations 矩阵、选中路径、原理图和面板可见性。重新打开工程后检查旧的复核状态已经清除。

## 本机构建

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

完整 CTest 通过 1,093 项。CLI 二进制及 Colorlight 全工程方向 SVG 与上一阶段逐字节一致。安装包内的 Cocoa 版复测重跑后面板可见、状态筛选与方向不变，以及路径和原理图仍对应同一条路径。

DMG 通过完整性、应用签名和 arm64 架构校验。通过 Launch Services 冷启动本地构建，两次观察到同一进程的可见窗口。安装包 `OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `447ccccf16d133dfce86413b73c3ee56fdd1449e3ba37d205935bd00fa284c93`。
