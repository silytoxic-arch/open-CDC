# 记录 CDC 组合环路的截断位置

基线为本地提交 `3c0461f`，OpenCDC 0.96.1。分析器遍历组合逻辑的上游依赖时会截断回边，以便继续分析。此前严格验收提前读取截断计数，导致首次出现在已约束输出中的组合环路没有计入验收。最小复现中，`a = b ^ d` 与 `b = a & d` 构成已约束输出 `a` 的反馈。旧版命令 `opencdc analyze --require-clean` 返回 `0`，新版报告 `GR-COMB-LOOP` 和一个 `combinational-loops` 阻断并返回 `5`。移除反馈后仍返回 `0`。

严格验收现在读取分析结束时的总数。桌面 Report 和 HTML 显示依赖与使用该依赖的输出及其源码位置。桌面端可以从两端分别跳转至源码。两种预览最多显示 500 条。JSON 新增 `cdc.combinationalLoopCuts` 并包含所有截断事件。每个事件对应一次回边截断，分析反复遍历同一个物理环路时可能产生多条记录。明细覆盖 CDC 实际追踪到的依赖，作为全设计环路检查时覆盖范围有限。Strict CDC 策略仍为版本 3，JSON 仍为格式版本 2。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **814/814**，覆盖只在输出中发现的环路、有寄存器和输出的并存环路、无环路对照，以及桌面端的双端定位。
- 对照 **109 个固定 SV/VHDL 工程配置**。既有的诊断、时钟分析、RTL、CDC 路径和验收结果一致。每个配置新增的截断明细条数和验收计数一致。
- 从只读 DMG 运行三个定向用例和两个真实工程的原生 Qt 验收。Template MiSTer 报告 5 个组合环路截断。Cam2DVI 保持 20 个时钟、7,006 个归域寄存器和 226 条 CDC 路径。DMG 与压缩包的 CLI 定向报告一致，包内 README 与源码一致。DMG 完整性、应用临时签名和两种产物的 SHA-256 检查均通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "$PWD/comb-loop-cuts-packages"
```
