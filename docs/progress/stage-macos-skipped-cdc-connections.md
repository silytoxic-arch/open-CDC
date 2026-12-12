# 定位因时钟域缺失而跳过的连接

基线为本地提交 `de7cc4e`，OpenCDC 0.96.1，Strict CDC 策略版本 3。原报告只给出缺失时钟域的计数和诊断举例。现在两个阻断项都能打开 **Skipped Connections**，双击源或目的列可定位相应的源码。

每行对应一个源节点、目的寄存器和功能引脚。两侧都没有时钟域时，行会标记为 `both`，计入缺失源的明细。源阻断项按节点去重，目的阻断项统计从有时钟域的源出发的跳过连接。已检查的异步复位仍出现在 CDC 路径中。

HTML 每类最多显示 500 条并标注总数。桌面与 JSON 提供完整明细。JSON 格式版本仍为 2，新增的 `cdc.skippedConnections` 包含两组列表及源、目的位置和本次分析内的节点 ID。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3，项目告警作为错误。Release CTest **811/811**。用例覆盖同一源扇出、同一目标的数据和使能引脚、两侧均缺时钟域、异步复位、源与目的定位以及超过 500 条的报告。
- DE2-115 原工程的两个未定时源对应两条跳过连接，包括 `fpga.SW`，仍有 16 条 CDC 路径。MiSTVGA 原工程补齐了 2,786 条缺源时钟的连接和 16 条流向无时钟域目的端的连接，仍有 316 条 CDC 路径。两个工程的既有分析与验收字段一致。
- 对照 **109 个固定 SV 和 VHDL 工程配置**的严格验收报告，原有字段逐项一致。核对新增的 13,700 条源侧和 20 条目的侧明细，去重源数及目的侧行数与各工程已有计数对应。
- 从只读 DMG 执行三个定向用例，并验证 DE2-115 与 MiSTVGA 的原生 Qt 导航。Cam2DVI 对照保持 20 个时钟、7,006 个归域寄存器和 226 条路径。包内 CLI 与压缩包报告一致。DMG 完整性、签名和 SHA-256 校验通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/skipped-cdc-connections-packages"
```
