# 在 Tcl 中按实际对象返回时钟集合

基线为本地提交 `124dc2c`，OpenCDC 0.96.1、Strict CDC 策略 98。最小工程声明两个时钟，输出由第一个时钟驱动，输出延迟引用第二个时钟。基线把 `all_clocks` 表示为一个通配项，带非法选项或额外参数时也返回同一项。它会执行条件 `[llength [all_clocks]] == 1` 下的错误例外分支，隐藏异步输出并让严格验收返回 0。提前保存的集合还会匹配查询之后才建立的时钟。

策略 99 将执行查询时已经声明的时钟作为对象返回，包含显式生成时钟。集合可用于 Tcl 计数、索引和遍历。对象名按字面值匹配，名称中的通配符字符保留原义。查询接受 `-quiet` 和 `-verbose`。非法选项或额外参数产生带源位置的诊断，查询结果为空。Vivado 的查询范围及选项见 [AMD UG835](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/all_clocks)。

## 本地 macOS 验证

- 无参数和两时钟计数的正确分支均保留有效例外，严格验收返回 0。
- 单时钟分支、无效选项、提前保存的集合和名称含通配符的时钟均保留 `clk_a` 到 `clk_b` 的输出跨域，严格验收返回 5。额外参数同样保留跨域，并因约束语法错误返回 1。
- 单元回归覆盖空集合、显式生成时钟、列表索引与遍历。CLI 回归检查七个工程的 JSON 和 HTML。
- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，929 项 CTest 全部通过。
- 固定 SystemVerilog 和 VHDL 语料的 109 个工程配置完成对比。诊断、时钟分析、CDC、严格验收判定及建议 SDC 与策略 98 基线一致。
- 只读挂载 DMG 后，用包内 CLI 和原生 Cocoa GUI 验证同一组用例。核对两个包内的文档、arm64 CLI 及桌面应用，并通过本地 ad hoc 签名和 SHA-256 校验。

检测到另一处待修复的条件分支。使用 `llength [get_clocks -quiet absent]` 时，策略 99 仍会计入一个无匹配对象的查询选择器。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/all-clocks-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/all-clocks-packages"
```
