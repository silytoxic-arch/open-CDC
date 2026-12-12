# 识别 Tcl 求值后的时序例外端点

基线为本地提交 `3c233cf`，OpenCDC 0.96.1、Strict CDC 策略 94。把两个直接的 `get_cells` 端点分别放进 Tcl `concat` 和 `list` 后，基线只将整个例外记在忽略摘要里。单侧 `set_false_path -from [get_clocks A]` 同样被跳过。最小工程中的 A→B 寄存器连接因此从有例外的跨域变为时钟关系未知。用法参见 [AMD 的 false path 说明](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/False-Paths)与 [最大延时命令](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/set_max_delay)。

策略 95 按 Tcl 求值后的对象集合区分时钟和寄存器端点。由列表和过程返回的集合可用于两个方向的选择器。单侧时钟例外匹配寄存器路径的发射域或捕获域。接收或发射存在多个候选域时，只有匹配该路径中的全部相关时钟对才会附上时序例外。建议 SDC 避免生成会把已有单侧时钟例外扩展到反方向的时钟组。

空集合、未解析的变量和混入普通文本的集合分别报告未匹配或未支持的端点。严格验收对这些覆盖缺口保留阻断。时序例外继续保留结构跨域和规则检查。

## 本地 macOS 验证

- 三时钟工程中的两个组合端点例外只匹配 A→B 与 C→B。单侧发射例外仅匹配 A→B，单侧捕获例外匹配指向 B 的连接，反向 B→A 继续显示关系未知。组合端点的 `set_max_delay -datapath_only` 保留预期范围。
- 单个寄存器的时钟引脚同时声明 A 和 A2 时，单独选择 A 的例外仍保留聚合路径的未知关系。选中 A 与 A2 后，同一条路径显示已匹配的时序例外。两组均保留全部结构跨域。
- 缺失变量的最小工程在普通 CLI 分析中返回 0，严格验收返回 5。HTML 报告记录 `ignored-constraint-options`。无效或空集合的反例保留三条待审查路径。
- 使用 `analyze --quiet --require-clean --json ... --suggest-sdc ...` 对比固定 SystemVerilog 与 VHDL 语料的 109 个工程配置。CDC 路径、严格验收判定和 2,856 条未驱动依赖诊断均与基线一致。以下两个工程也分别通过原语料的控制台断言。
- 固定 f32c 提交 `546d817ee66a58dd282c44c8cc845b608b9b111c` 的 ULX3S 工程在原始 LPF 第 281 与 285 行补充两条端点未匹配提示，指出已跳过的例外。15 条 CDC 路径和 13 条警告与基线一致。
- 固定 verilog-ethernet 提交 `77320a9471d19c7dd383914bc049e02d9f4f1ffb` 的 DE2-115 工程通过 `rgmii_io.sdc` 为每个 RGMII 接收接口指定边沿与 setup、hold 检查。建议 SDC 将组限定为四对跨接口时钟，各接口内部的实际接收时钟与虚拟时钟保留原有检查。16 条 CDC 路径与基线一致。
- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，925 项 CTest 全部通过。DMG 与 tar.gz 中的 CLI 与构建字节一致。只读挂载后，CLI、HTML、建议 SDC 及 Cocoa GUI 均通过专项验收，应用使用本地 ad hoc 签名，两个文件均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/timing-endpoints-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/timing-endpoints-packages"
```
