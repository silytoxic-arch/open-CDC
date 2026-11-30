# Cam2DVI DDR3 整板网表

基线为 PR #19 的 `fa97862c22da1ca4cf3ce3c6474aa2063aeb9292`，版本 0.96.1，Strict CDC 策略版本 2。

## 固定输入

Sipeed TangMega-138KPro-example 固定于 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0。由原板 `cam2hdmi_alt/cam2dvi/cam2dvi.gprj` 和 `impl/cam2dvi_process_config.json` 导入，保留器件 GW5AST-LV138FPG676AES、顶层 `top` 和原板 `TMDS_60HZ.sdc`。导入后的工程显式选择原始 `Video_Frame_Buffer_Top.vo` 和 `DDR3MI_400M.vo`。测试从固定提交读取上游网表。[固定工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

## 模型与结果

- 基线的公开 DDR3 网表有 328 个未解析原语实例。候选支持两类 LUT 选择器、双向和三态引脚、SDPX9B，以及此板 DDR PHY 配置的结构分析。Gowin 双向缓冲器明确声明从外部引脚读取，内部驱动仍可单独追踪。
- 整板默认模式完成 CDC 分析。20 个时钟，7,006 个寄存器全部归域，290 条跨域路径，0 项错误。保留原板 `clk_x1` 的 10 ns 约束。每个 `DQSR90` 追到不同的外部 DQS 管脚，每个 `DQSW270` 追到 `mem_clk`。引擎单测验证双边沿采样和数据向 DMA 时钟的真实交叉。
- Strict CDC 返回 3。报告含 10 项警告，其中包括 PHY 时序与校准缺口、原板 SDC 中独立出现的 `-group` 行及约束周期差异。校准输出无推定时钟域，原板的 13 条违规路径仍报告。分析描述结构依赖，硬件相位、串行位序和时序验证需要独立证据。[GPIO UG304](https://cdn.gowinsemi.com.cn/UG304E.pdf) · [时钟 UG306](https://cdn.gowinsemi.com.cn/UG306E.pdf) · [BSRAM UG285](https://cdn.gowinsemi.com.cn/UG285E.pdf)
- Icarus Verilog 13.0 验证 9/36 位转换、包含奇偶位的写屏蔽、旁路与流水输出、复位、选择器及差分引脚方向。补充仿真覆盖 9、18、36 位组成的全部 18 种端口宽度与读取方式组合。
- macOS 15.3.1 arm64，Apple Clang 17.0.0，Qt 6.8.3。Debug CLI 725 项及 Release Qt 739 项 CTest 全部通过。图测试核对双向引脚的驱动和读取两条路径，引擎测试覆盖外部 DQS 的显式 SDC 时钟。

## 复现入口

```sh
bash tools/ci/gowin-cam2dvi-netlists.sh build/macos-gui/bin build/cam2dvi build/corpus-sv/TangMega-138KPro-example
iverilog -g2012 -s ddr3_cells_tb -o build/gowin-ddr3-cells.vvp src/frontend/primitives/gowin.v tests/reference/gowin-ddr3-primitives/ddr3_cells_tb.v
vvp build/gowin-ddr3-cells.vvp
ctest --test-dir build/macos-cli --output-on-failure --no-tests=error --parallel 5
ctest --test-dir build/macos-gui --output-on-failure --no-tests=error --parallel 5
bash tools/ci/sv-corpus.sh build/macos-gui/bin build/corpus-sv
bash tools/ci/vhdl-corpus.sh build/macos-gui/bin build/corpus-vhdl
```
