# macOS 工程编辑与失败恢复

基线为本地提交 `dfab4bb`，OpenCDC 0.96.1。混合 HDL GUI 用例复现了打开不存在的工程时清空原分析诊断。Gowin 用例复现了打开编辑器后确认会改变工程配置。

- 打开或保存失败时，Messages 保留当前分析的诊断并显示操作错误。原工程、源码视图、分析结果和 Strict CDC 判定仍可查看。新建或编辑的草稿在写入成功后成为活动工程，写入失败可在原编辑器中重试。
- 桌面项目文件通过 `QSaveFile` 原子写入，回归验证目标目录内同名的 `.tmp` 邻近文件完整保留。成功切换工程会清除旧分析、旧源码和行高亮。
- 编辑器在原配置上应用界面中的改动，保留厂商导入信息、Gowin 原语选项、自动选顶层策略及对 `.v` 应用 SystemVerilog 的设置。导出后的工程以现有项目格式记录这些分析选项。

## 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3。Release CTest 751/751 项通过。混合 HDL 和 Gowin GUI 回归覆盖打开失败、保存失败、成功重试、项目切换和设置往返。Gowin 夹具使用 `.v` 中的 SystemVerilog 语法，并带两份选定的网表。
- 从只读挂载的本地 DMG 运行原生桌面，打开固定的 Cam2DVI 原始 `.gprj` 及两份公开网表，编辑并保存后重新打开。GUI 完成 19 份源文件和原始 SDC 的分析，结果仍有 226 条路径。包内 CLI 的展开、时钟、CDC 和 Strict CDC 与上一构建逐项一致。工程输入和边界见 [Cam2DVI 验证](stage-gowin-netlist-import.md)。
- arm64 DMG 和 TGZ 均已生成，DMG 内容和应用临时签名通过校验，两个文件通过 SHA-256 核验。

```sh
ctest --test-dir build/macos-gui -C Release -R 'gui.project_edit' --output-on-failure
ctest --test-dir build/macos-gui -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/macos-gui/CPackConfig.cmake -C Release -B build/macos-packages
```
