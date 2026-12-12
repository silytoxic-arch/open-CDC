# 寄存器路径和异步复位组的时序例外覆盖

基线为本地提交 `fb785d5`，OpenCDC 0.96.1。两域之间的四位寄存器直连使用 `set_false_path -from [get_cells sent_reg] -to [get_pins {q_reg[2]/D}]` 时，旧版把整条四位路径标为已匹配。按该时序例外添加豁免会导致 Strict CDC 通过。只限定源位也会把该例外错误关联到整组。

寄存器路径保留原有聚合、指纹和报告字段。分析器用实际的源位和目的寄存器位校验例外覆盖。组合依赖范围存在空洞时，按需追踪各个目的引脚位读到的实际源位。只有完整覆盖才能关联可用于按例外选择的豁免。

异步复位组在所有成员之间核对覆盖。一条命令覆盖整个组时，报告可关联这条命令。各成员分别由不同命令覆盖时，保留异步判定并记录说明。组中存在未覆盖成员时，整组保留原有时钟关系。

## 本机验证

在 macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3 下运行。Strict CDC 策略版本为 3。

- **768/768** 项 Release CTest 通过。新增回归覆盖源位、目的位、稀疏依赖、复位组缺少覆盖、分别覆盖和共同覆盖。
- 与上一安装包的 CLI 对照 **107 个固定的真实工程配置**。106 个完全一致。FMCOMMS2 使用 ADI HDL 提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f`，其三个复位组的成员分别由原始 `ad_rst_constr.xdc` 第 41 至 43 行覆盖。仅这三个组的说明和 `timingException` 字段变化，路径总数 78、时钟关系、规则命中及汇总一致。
- 从只读挂载的 DMG 运行原生 Qt 和 CLI。只覆盖一位的四位路径保留原有宽度和风险，豁免未命中，Strict CDC 阻断。覆盖四个位的对照中，豁免命中且验收通过。压缩包中的 CLI 对单个位例外给出相同结果。应用使用本机临时签名，DMG 与压缩包均通过 SHA-256 校验。
- Cam2DVI 原始 Gowin 工程和两份综合网表的直接分析与导出后重载一致。与上一构建对照时，诊断、展开、时钟、CDC 和验收结果一致，保留 20 个时钟、7,006 个归域寄存器及 226 条路径。

现有引脚角色仍将数据与使能归入同类。独立用例在 `-to [get_pins q_reg/D]` 下错误关联进入 `CE` 的跨域，按例外添加豁免后可使 Strict CDC 通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/register-exceptions-final-packages"
```
