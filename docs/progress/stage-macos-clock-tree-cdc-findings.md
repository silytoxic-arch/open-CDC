# macOS 时钟树 CDC 路径复核

基线为 `36f04be`。Clock Tree 按分析完成后的路径状态在时钟族摘要和时钟卡片上显示 CDC 违规数与待复核数。待复核数包含 `needs-review` 和 `potential-risk`。时钟族按违规路径数优先排列，违规数相同时按待复核数和时钟数排列。图和 SVG 均显示相同计数。

同一条路径在发起和接收端各自所属的范围内最多计一次。无发起时钟的异步复位路径计入接收端。时钟族的 **Review CDC paths** 和单个时钟的右键菜单打开对应的路径、判定与原理图。**Back to filtered paths** 恢复原来的筛选和选中路径。重新分析后根据新结果重新生成计数和路径范围。

## 验证

- 合成例覆盖同族、同一时钟、跨族、无时钟发起、无效时钟和已豁免安全路径，核对卡片和 SVG 的计数。
- 用 `endpoint_evidence_split_mixed` 复核同一时钟方向的 1 条违规路径和 1 条待复核路径，核对从时钟树打开两个路径及原理图，返回后恢复筛选。
- Colorlight 的 25 MHz 时钟族显示 0 条违规和 118 条待复核路径。与前一阶段的 CLI JSON 交叉核对，118 条均涉及派生时钟 `sysclk`。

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

完整 CTest 通过 1,093 项，CLI 二进制与上一阶段逐字节一致。包内 Cocoa 复测路径跳转与原筛选恢复。示例 SVG 在打包与非打包版本间逐字节一致，Colorlight SVG 去除临时原语目录差异后逐字节一致。Quick Look 显示新增计数及最右侧卡片。

DMG 通过完整性、应用签名和 arm64 架构验证。新安装的应用通过 Launch Services 冷启动，并两次核对同一进程的可见窗口。本地安装包 `OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `c06a67eb655bdee23aca2acbddbc609f762b4ccd3af9737bb20b307f981bbd50`。
