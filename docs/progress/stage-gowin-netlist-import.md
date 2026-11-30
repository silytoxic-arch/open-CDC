# Gowin 原始工程选择网表

基线为 PR #22 的 `91c398d22106d610ba97b80f0eb14216c9110350`，OpenCDC 版本 0.96.1，Strict CDC 策略版本 2。

## 导入方式

- CLI 的 `analyze` 和 `import` 支持重复使用 `--gowin-netlist <file.vo>`。路径可用绝对路径，也可相对 `.gprj` 所在目录。每个选择匹配一个启用的同目录、同名的 `.v` 或 `.sv`。诊断列出实际采用的网表。
- Qt 的 **File → Open Gowin Project with Netlists** 用于打开原始工程。`Add Netlists` 可重复打开文件选择器，适用于分别生成的网表所在的不同目录。**Save Project As** 将选定的源文件记录到版本 1 的 `.ocdc.json`。
- 原位替换保留源文件顺序、语言设置、VHDL 库、综合配置和约束。选择错误会指出具体路径，覆盖重复选择、匹配歧义、已启用网表、禁用或无匹配源、目录、缺失文件以及非 Gowin 项目。网表与原源码的实现等价性由工程提供。

## Cam2DVI 验证

使用固定公开 Sipeed 提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，器件 GW5AST-LV138FPG676AES。输入为原始 `cam2dvi.gprj`、综合设置、`TMDS_60HZ.sdc` 以及公开帧缓冲和 DDR3 网表。[固定工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

- 使用工程默认源文件时，前端报告两项无法解析的模块。显式选择两份公开网表后，直接分析、导入后重开与基线手工选择的工程具有相同的展开、时钟、CDC 和验收结果。报告识别 20 个时钟，7,006 个寄存器全部归域，产生 226 条跨域路径，无分析错误。
- Strict CDC 返回 5，报告 219 条时钟关系未知的跨域、原始 SDC 续行问题，以及 DDR PHY 校准和时序验证缺口。Qt 使用原始工程与两份网表完成烟测。
- macOS 15.3.1 arm64、Apple Clang 17.0.0 与 Qt 6.8.3 上，732 项 Debug CLI 测试和 747 项 Release Qt 测试全部通过。107 个未选择网表的既有工程配置与基线的诊断、时钟、归域和 CDC 结果一致。

```sh
opencdc analyze cam2dvi.gprj \
  --gowin-netlist src/video_frame_buffer/Video_Frame_Buffer_Top.vo \
  --gowin-netlist src/ddr3_memory_interface/DDR3MI_400M.vo \
  --require-clean --json cdc-result.json
bash tools/ci/gowin-cam2dvi-netlists.sh build/macos-gui/bin build/cam2dvi build/corpus-sv/TangMega-138KPro-example
```
