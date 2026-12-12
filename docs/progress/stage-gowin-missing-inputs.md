# Gowin 缺失输入的导入与严格验收

基线为本地提交 `dacacb1`，OpenCDC 0.96.1，Strict CDC 策略版本 3。最小工程具备可分析的顶层和一份 SDC，另有两条启用的引用指向缺失的生成 RTL 及 SDC。基线直接分析返回 5。导出后重开的配置只包含现存文件，Strict CDC 返回 0。另一个用例将目录作为 SDC，基线把它计为已读取文件并返回 0。

- Gowin 导入保留启用的 HDL、SDC 引用及原始顺序。缺失项出现在直接导入的诊断和导出配置中。直接分析和重开后分别使用 `FE-FILE-NOT-FOUND` 或 `CON-OPEN` 报告读取错误，CLI 返回 1。
- 共享文本读取要求路径指向常规文件，并检测读取失败。有效空文件可以读取，目录路径会触发 `CON-OPEN`。
- 补齐生成输入后，可通过同一份导出配置重新分析。旧版导出若已删除引用，需要从原始 `.gprj` 重新导入来恢复这些路径。

## 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3。Release CTest 754 项全部通过。CLI 用例核对直接分析和导出重开、缺失项的依次恢复、禁用输入、真实空 SDC 和目录。单测覆盖源码顺序、网表替换、有效空文件和多次读取拼接。
- 从只读挂载的 DMG 运行包内 CLI，缺失输入和目录用例阻断，恢复后通过。包内原生 Qt 对恢复的工程显示通过，对目录 SDC 显示分析错误和未完成阶段。DMG、应用临时签名及 SHA-256 校验通过。
- 107 个固定工程配置的展开、RTL、时钟、CDC 和分析诊断与基线一致。使用原始约束与两份公开网表的 Cam2DVI 保持 20 个时钟、7,006 个归域寄存器、226 条路径和相同的 Strict CDC 判定。工程输入见 [Cam2DVI 验证](stage-gowin-netlist-import.md)。

```sh
ctest --test-dir build/macos-gui -C Release -R 'gowin_missing|Source text' --output-on-failure
ctest --test-dir build/macos-gui -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/macos-gui/CPackConfig.cmake -C Release -B build/macos-packages
```
