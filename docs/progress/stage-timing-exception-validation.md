# 时序例外校验与输出跨域

基线为本地提交 `e5eedcc`，OpenCDC 0.96.1，Strict CDC 策略版本 3。最小工程的输出由 `clk_a` 驱动，接收端按独立的 `clk_b` 采样。基线在下列情况下都报告零条输出跨域并通过严格验收。

- `set_false_path` 带多余位置参数。
- `set_max_delay -datapath_only` 缺少延迟值或使用非数值。
- 有效的 `set_max_delay -datapath_only` 指向该输出。

解析器现在拒绝不完整的时序例外和无法解析的选择参数，保留对应诊断与 CDC 记录。最大延迟提供约束值。输出跨域检查只有在有效的 false path 覆盖该输出时才应用现有豁免语义。 [Vivado set_false_path](https://docs.amd.com/r/2023.1-English/ug835-vivado-tcl-commands/set_false_path?contentId=aUYXOM2FBnVFrYkfj~W3QA) · [Vivado set_max_delay](https://docs.amd.com/r/2025.1-English/ug835-vivado-tcl-commands/set_max_delay)

真实约束常在 Tcl 中读取生成时钟的周期并据此计算延迟。周期尚待解析时，解释器保留其来源，经变量和算术表达式传递。这样的约束仍能关联已有的端点。直接输入或由无效运算产生的非有限值会被拒绝。

## 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3。Release CTest 762 项全部通过。覆盖多余参数、缺少值、非法数值、错误的查询选项、合法 false path 及由时钟周期产生的延迟表达式。
- 重跑 107 个固定的真实工程配置，展开、RTL、时钟、CDC 路径和诊断均与基线一致。其中包含从 Tcl 的时钟周期属性计算时序例外的 Arty、Nexys Video、Taxi 和 open-logic 工程。
- 从只读挂载的 DMG 运行 GUI 和 CLI。有效 false path 通过验收，有效最大延迟和各类无效例外均保留一条输出跨域。Cam2DVI 保持 20 个时钟、7,006 个归域寄存器和 226 条路径，结果与上一构建逐项一致。DMG、应用临时签名和 SHA-256 校验通过。

```sh
ctest --test-dir build/macos-gui -C Release -R 'Clock-derived delay|Timing exceptions require|cli.strict_cdc_check' --output-on-failure
ctest --test-dir build/macos-gui -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/macos-gui/CPackConfig.cmake -C Release -B build/macos-packages
```
