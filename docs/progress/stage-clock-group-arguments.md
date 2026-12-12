# 无效时钟分组的 CDC 路径保留

基线为本地提交 `ecfb3aa`，OpenCDC 0.96.1，Strict CDC 策略版本 3。最小设计的 `top.sent` 到 `top.q` 在两个独立时钟间存在一条跨域。基线接受了非时钟对象和多余位置参数，生成互斥关系，导致路径消失并通过严格验收。未知选项和缺失的选项值已有诊断，但基线也应用了剩余的分组。

| 分组输入 | 基线路径 / 退出码 | 修复后路径 / 退出码 |
|---|---:|---:|
| 有效互斥声明 | 0 / 0 | 0 / 0 |
| 用 `get_ports` 集合充当 `-group` | 0 / 0 | 1 / 1 |
| 多余位置参数 | 0 / 0 | 1 / 1 |
| 缺失 `-group` 参数值 | 0 / 1 | 1 / 1 |
| 未知选项 | 0 / 5 | 1 / 5 |

解析器先解析唯一选项前缀，再检查参数完整性。无效分组整体跳过。直接提供时钟名和使用 `get_clocks` 获取集合的分组继续有效。合法的单组声明及常用的 `-quiet`、`-verbose` 参数可用。分析保留诊断供验收核查。 [Vivado Tcl 命令参考](https://docs.amd.com/r/2025.1-English/ug835-vivado-tcl-commands/set_clock_groups)

## 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3 上，Release CTest 760 项全部通过。单测覆盖参数类型、位置参数、参数值缺失、未知选项和合法缩写。CLI 回归核对路径端点、退出码及 JSON 和 HTML 判定。
- 107 个固定真实工程配置复测通过，诊断、展开、RTL、时钟和 CDC 结果均与基线一致。
- 从只读挂载的 DMG 运行包内 CLI 和原生 Qt 验证合法声明及无效声明。Cam2DVI 保持 20 个时钟、7,006 个归域寄存器和 226 条路径，报告与上一构建一致。DMG、应用临时签名和 SHA-256 校验通过。

```sh
ctest --test-dir build/macos-gui -C Release -R 'Clock groups|clock group|cli.strict_cdc_check' --output-on-failure
ctest --test-dir build/macos-gui -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/macos-gui/CPackConfig.cmake -C Release -B build/macos-packages
```
