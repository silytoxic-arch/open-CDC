# 校验纯 VHDL 输入端口的连接覆盖

本阶段以本地提交 `92b8e04` 为基线，版本为 OpenCDC 0.96.1。旧版会将分片输入漏接的位和无默认值的 `open` 输入位展开为 `X`，两个最小用例的 Strict CDC 均返回 `0`。整个必接输入被省略或设为 `open` 时，旧版在追踪到该输入后以未驱动诊断阻断，返回 `5`。新版四例均在端口绑定时返回 `1`，以 `VHDL-PORT-MAP` 标出实例或关联的位置，并附端口声明位置。

有默认值且显式留空的输入位使用默认表达式的对应位。其余位保留实际连接。验证包括同一输入两处独立的留空位、完整分片、整端口默认值，以及在声明作用域内用常量和已绑定泛型计算的组件端口默认值。旧版在两个分片默认值用例中都留下了 `X`。关联规则参考了 [IEEE P1076 工作组的 VHDL-2019 修订 LCS-2016-001](https://www.eda-twiki.org/cgi-bin/view.cgi/P1076/LCS2016_001)。Strict CDC 仍使用策略版本 4。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **834/834** 通过，涵盖 CLI、原生 Qt 和安装树。
- Open Logic 固定提交 `d9f123aae1c6022288782668067311f9794da0a2`，采用 PSI HDL Library License 1.0。以 `olo_base_fifo_async` 为独立模块顶层，使用 `Width_g=8`、`Depth_g=16`，保留原 profile 的 SDC/Tcl 约束。等效分片版的时钟分析、7 条 CDC 路径、RTL 统计、诊断和验收逐项一致。漏接 `i_ram.Wr_Data(0)` 或将其改成 `open` 后，旧版仍报告 7 条路径、零分析错误，新版分别报告覆盖 7/8 位和缺少默认值。
- 对照 **109 个固定 SV/VHDL 工程配置**。时钟分析、CDC 路径和验收结论一致，`CDC-UNDRIVEN` 诊断均为 2,860 条。6 个配置的既有诊断顺序有差异，复跑确认每条诊断的出现次数一致。
- 只读 DMG 验证 9 个 CLI 与原生 Qt 定向用例。包内 CLI 复验 Open Logic 的四个配置及 Cam2DVI 报告，另用包内原生 Qt 验证 Template MiSTer。忽略运行时间字段后，DMG 与压缩包的定向 JSON 一致。镜像完整性、应用的本地临时签名和两个文件的 SHA-256 校验均通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "$PWD/native-vhdl-input-coverage-packages"
```
