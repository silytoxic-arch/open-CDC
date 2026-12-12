# SDC 时钟分组缺失续行

基线为 PR #21 的 `05410c51856ff5bb5d9293ca863c92cf739d54bb`，版本 0.96.1，Strict CDC 策略版本 2。

## 解析与独立对照

- Tcl 把未续行的换行视为命令结束。独立 Tcl 解释器确认，缺少续行时只运行了首行分组，随后报出无此 `-group` 命令。加上续行符后，解释器在同一命令收到两个分组选项。合法的单组声明对该组与其他所有时钟生效。[Tcl 语法](https://www.tcl-lang.org/man/tcl8.6.13/TclCmd/Tcl.html) · [Vivado 命令参考](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/set_clock_groups?contentId=cnJ6nwutH_HTdAzd_G~R4Q)
- `set_clock_groups` 紧接字面 `-group` 命令时，分析定位首行并给出 `CON-CLOCK-GROUP-CONTINUATION`。残缺的分组及相邻片段均不执行。继续读取后续独立命令。合法续行、显式命令分隔、合法单组以及已定义的同名 Tcl 过程均保留原语义。原始约束文件由用户维护，分析期间只读。
- 三时钟用例中，缺少续行的物理互斥约束曾隐藏源寄存器到两个目的域的路径。候选报告两条关系未知的路径。合法两组约束只过滤明确的互斥对，留下另一条路径。合法单组覆盖两个时钟对。

## 原始 Cam2DVI 工程

固定输入为 Sipeed `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`。使用 GW5AST-LV138FPG676AES、原始工程与综合配置、公开帧缓冲和 DDR3 网表以及原始 SDC。只在独立对照副本中移除分组块或补上续行符。[固定工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

| 分析输入 | 跨域路径 | 关系未知 | 规则违规 | Strict CDC 退出码 |
|---|---:|---:|---:|---:|
| 基线与原始 SDC | 290 | 219 | 13 | 3 |
| 候选与原始 SDC | 226 | 219 | 0 | 5 |
| 候选与移除残缺声明的对照 | 226 | 219 | 0 | 5 |
| 候选与只补齐续行的对照 | 503 | 72 | 226 | 3 |

原始 SDC 新告警位于第 20 行，替代六条未知命令告警。20 个时钟和 7,006 个寄存器归域保持一致。`mem_clk`、`clk_x1` 和 `clk_74_25` 恢复同源关系。原始输入与移除分组的对照具有相同的时钟关系和 CDC 路径。单纯补齐续行会应用七个显式异步分组，这项对照只验证语法后果。严格验收继续报告未知时钟关系、协议以及 DDR PHY 校准和时序缺口。

对比 107 个既有工程配置的 CDC 路径、时钟、诊断、归域和寄存器数据，结果一致。macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3 上的 729 项 Debug CLI 和 743 项 Release Qt CTest 全部通过。两个构建都使用原始 Cam2DVI 输入完成回归。

## 复现

```sh
ctest --test-dir build/macos-cli --output-on-failure --no-tests=error --parallel 5
ctest --test-dir build/macos-gui --output-on-failure --no-tests=error --parallel 5
bash tools/ci/sv-corpus.sh build/macos-gui/bin build/corpus-sv
bash tools/ci/vhdl-corpus.sh build/macos-gui/bin build/corpus-vhdl
bash tools/ci/gowin-cam2dvi-netlists.sh build/macos-gui/bin build/cam2dvi build/corpus-sv/TangMega-138KPro-example
```
