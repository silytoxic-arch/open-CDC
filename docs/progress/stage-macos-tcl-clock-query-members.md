# 按已确认的时钟成员执行 Tcl 列表操作

基线为本地提交 `10bf48d`，OpenCDC 0.96.1、Strict CDC 策略 99。一个由 `clk_a` 驱动的输出对独立的 `clk_b` 有输出延迟约束。基线将 `get_clocks -quiet absent` 的无匹配选择器计为一项，错误进入应用 false path 的分支。通配结果索引也会返回选择器，导致 `end` 实际覆盖所有匹配时钟。两个用例均隐藏跨域并通过严格验收。

策略 100 记录查询执行时可确认的成员。Tcl 的 `llength`、`lindex` 和 `foreach` 使用这些对象。重叠模式在同一查询内去重，已保存的查询保留原有成员，索引与遍历保留精确时钟名称。可验证的名称、连接和周期用于匹配。暂时无法确定成员的表达式会报告源位置，并跳过依赖这个结果的分支或循环。条件作为返回值使用时保留待解析标记，外层数值表达式和最大延时约束继续记录需要复核的数值与端点。建议 SDC 暂缓派生时钟和时钟分组建议。直接传给约束的选择器继续在时钟分析阶段解析。Vivado 查询定义见 [AMD UG835](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/get_clocks)。

## 本地 macOS 验证

- 空结果、`end` 索引、早期保存的结果及依赖派生展开结果的 Tcl 条件，均保留 `clk_a` 到 `clk_b` 的跨域，CLI 返回 5。尚不能确定成员的条件显示 `CON-TCL-CLOCK-COLLECTION` 并跳过两条分支。
- 多模式去重计数、以可验证周期过滤后遍历、直接使用派生展开选择器，均应用预期例外，CLI 返回 0。单元回归覆盖空集合、字面名称、索引、连接查询和无效的对象与文本混合列表。
- 以厂商脚本常用的条件返回值和 `min(...)` 写法复现数值传播。回归确认最大延时仍有待解析限制诊断，相关范围不会变成语法错误，建议 SDC 不生成时钟分组。
- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，931 项 CTest 全部通过。
- DMG 只读挂载后在包内 CLI 和 Cocoa 桌面版复核八个用例。校验两个包的文档、arm64 二进制及应用的本地 ad hoc 签名，记录 SHA-256。

## 真实工程差异

固定 SystemVerilog 和 VHDL 语料的 109 个配置完成对比。Strict CDC 通过与阻断判定均与策略 99 基线一致。五个配置的结果有下述变化。

五个工程的 FIFO 和 PTP 等时序脚本查询寄存器连接的时钟，部分成员需要完整时钟模型才能确定。对应 Tcl 分支保留诊断，后续延时记录端点及未解析数值。各工程的跨域路径总数一致，缺少已验证覆盖的跨域保留未知时钟关系。五个工程均无新增分析错误，建议 SDC 暂缓生成时钟组。

| 工程 | 路径总数 | 未知时钟关系（基线 → 当前） | 建议时钟组（基线 → 当前） |
| --- | ---: | ---: | ---: |
| Arty Ethernet | 27 | 0 → 11 | 1 → 0 |
| Taxi ADM PCIE 9V3 | 603 | 288 → 430 | 4 → 0 |
| Corundum ZCU106 | 215 | 123 → 179 | 4 → 0 |
| Nexys Video | 16 | 0 → 7 | 0 → 0 |
| Taxi KC705 RGMII | 76 | 13 → 47 | 2 → 0 |

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-clock-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-clock-packages"
```
