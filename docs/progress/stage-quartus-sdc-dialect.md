# Quartus 约束方言的保存与重开

基线为本地提交 `8c3c518`，OpenCDC 0.96.1，Strict CDC 策略版本 3。最小 .qsf 使用 `set_false_path -from {sent} -to {q}`。直接分析在 `top.sent → top.q` 上关联时序例外，旧版导出重开后报告 `CON-IGNORED`，该路径的 `timingException` 为空。原 SDC 开头只包含常见的时钟和输入延迟约束。

Quartus 导入将项目属性 `constraintDialect` 设为 `quartus`。保存的项目继续按 Quartus keeper 集合解析普通端点名。项目编辑器可在 **Constraint dialect** 中选择 **Quartus SDC** 或 **Automatic**。旧项目缺少属性时沿用自动识别。项目格式仍为版本 1。

## 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3。Release CTest 759 项全部通过。CLI 回归比较原工程和导出工程的完整 CDC 对象，并确认时序例外指向原 SDC 第 5 行。Qt 回归覆盖设置显示、修改，以及原 Quartus 工程的保存和重开。
- 从固定 SV 语料检出重跑 11 个 Quartus 工程。原版直接分析、新版直接分析和新版导出重开的展开、时钟、RTL、CDC 及严格验收逐项一致。真实样本里的旧导出也可借助已有约束命令自动识别其方言。最小回归覆盖缺少该识别线索的输入。
- 从只读挂载的 arm64 DMG 运行包内 CLI 和原生 Qt 通过保存重开回归。Cam2DVI 仍识别 20 个时钟、7,006 个归域寄存器和 226 条路径。DMG、应用临时签名和两种包格式的 SHA-256 校验通过。

```sh
ctest --test-dir build/macos-gui -C Release -R 'Quartus constraint dialect|cli.import_vivado|gui.project_edit_quartus' --output-on-failure
ctest --test-dir build/macos-gui -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/macos-gui/CPackConfig.cmake -C Release -B build/macos-packages
```
