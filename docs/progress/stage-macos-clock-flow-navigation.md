# macOS 从路径详情定位 CDC 方向

基线为 `00a13e6`。从违规或待复核路径的详情点击 **Show in CDC Flows**，打开时钟域图并高亮发起端到接收端的方向。图会定位到对应页，并在窄面板中按宽度适配后滚动到选中方向。

当时钟族、搜索词或状态筛选隐藏该路径时，临时视图显示该方向及对应状态。**Back to filtered flows** 恢复此前的筛选和页码。临时视图支持单方向 SVG。重跑后若原方向和状态仍存在，可继续复核。旧路径详情链接随详情刷新失效。

## 本机构建与验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot clocks.png
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向用例覆盖跨页、窄窗滚动、方向筛选、旧链接失效，以及重跑中保留或恢复临时方向。混合关系用例核对真正的分析结果、对应箭头、原路径和筛选。Colorlight 板级工程用于复核时钟图和 SVG。

完整 CTest 通过 1,093 项。Colorlight 全工程方向 SVG 和 CLI 二进制与上一阶段逐字节一致。

包内原生 Cocoa 复测合成用例、混合关系用例和 Colorlight 板级工程。DMG 通过完整性和 SHA-256 校验，应用通过 arm64 架构及本地临时签名校验。通过 Launch Services 从工作区冷启动，两次相隔四秒观察到同一进程的主窗口。安装包 `OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `2b8b026fe66f81775d7624fd6484f4a166845598dacfa153621a87919f12be86`。
