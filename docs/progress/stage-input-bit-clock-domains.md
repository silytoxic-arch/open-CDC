# 输入端口按位归属时钟域

基线为本地提交 `ead91ef`，OpenCDC 0.96.1。最小用例把输入总线的两位分别约束到独立时钟 `a`、`b`，并将两位直接连接到按 `b` 采样的输出。旧版报告两个输出位都从 `a` 跨入 `b`。

输入延迟沿别名找到实际顶层输入位，每位保留自己的时钟及边沿集合。顺序依赖图在同一端口内将时钟集合相同的位归为一组，对跨段组合依赖保留每个时钟组。输出、寄存器采样和重汇聚分析使用同一组归属。时序例外继续匹配实际物理位。时钟统一的端口保留原有名称及路径指纹，拆分端口的报告使用明确的位、位段或拼接名称。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3。Release CTest **774/774**，Strict CDC 策略版本为 3。验证了跨层次直连、寄存器捕获、非连续同域位、未约束位、组合归约中的中间时钟组以及带源位选择的时序例外。
- 与上一安装包 CLI 对照 **107 个固定真实工程配置**，诊断、展开、RTL、时钟、CDC 及汇总一致。另用 65,536 位输入测试了在总线内部位上叠加第二个时钟延迟，组合归约和该位直连两个输出均报告这条跨域。
- 从只读挂载的 DMG 运行原生 Qt 和 CLI。分域用例只报告 `top.q[0]` 从 `clk_a` 跨入 `clk_b`，严格验收退出码为 5。都属于 `clk_b` 的对照通过验收。压缩包 CLI 给出相同的分域报告，两个安装包的 SHA-256、本机应用签名和 DMG 完整性均通过校验。
- Cam2DVI 原始 Gowin 工程及两份综合网表的直接分析与导出后重载一致。与上一构建对照，诊断、展开、时钟、CDC 和验收结果一致，包含 20 个时钟、7,006 个归域寄存器及 226 条路径。

另有一项已复现的输入延迟校验缺口。缺少数值的 `set_input_delay -clock clk [get_ports d]` 仍可给数据输入归域，并使最小用例通过 Strict CDC。省略该命令时，验收会报告未归域的输入来源。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/input-bit-clocks-packages"
```
