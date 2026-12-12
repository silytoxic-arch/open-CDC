# macOS 时钟对审查

基线 `0b621f3` 在 `endpoint_evidence_split_mixed` 工程中分析到两条 A → b 路径。一条经端点例外确认后按异步分析，另一条的时钟关系仍未知。基线汇总只有一行，使用第一条路径的关系将两条都计为异步。

新版按源时钟标签、目的时钟标签和路径关系分组。CLI、桌面报告、HTML 和 JSON 共用该汇总。JSON `cdc.clockPairs` 的字段保持原格式，混合关系的时钟对会出现多行。

在 macOS 的 **Report**，点击 **Crossings by clock pair** 中的路径数可打开对应组。**Clear clock pair filter** 恢复之前的路径过滤条件。切换到 Strict CDC 阻塞项、打开组外的路径或更换工程时，路径窗格会退出原时钟对范围。

## 回归验证

单元用例核对混合关系、相反方向和不同边沿分别统计，以及各组的路径状态计数。CLI 固定工程核对同一方向下的异步和未知各一条。Cocoa 自测逐一触发报告链接，核对路径、示意图和先前筛选的恢复，并验证无效链接和工程切换后的旧链接。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

10 项定向 CTest、Cocoa 审查自测和 960 项完整 CTest 均通过。

对照 109 个固定的 SystemVerilog 和 VHDL 工程配置，并逐组从路径原始记录重算计数。4 个配置合计增加 68 个关系组，包括 Corundum ZCU106 的 15 组、Taxi ADM_PCIE_9V3 的 50 组、Taxi RGMII KC705 的 2 组和 `dl_sync_example` 的 1 组。退出码、诊断、逐条 CDC 路径、严格验收判定、其余结构化分析数据和建议 SDC 均一致。

只读挂载 DMG 并完整解包 TGZ。两个 Apple Silicon 包均通过应用 ad hoc 签名及 SHA-256 校验，包内 Cocoa 应用通过时钟对导航回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" \
    --clock-pair-review-test "$PWD/build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/clock-pair-review-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/clock-pair-review-packages"
```
