# Cam2DVI DDR3 分频器时钟目标

基线为 PR #18 的 `f20155e771e3c82f6f2c083a84ebb7d810a15375`，版本 0.96.1，Strict CDC 策略版本 2。

## 原始输入与缺口

Sipeed TangMega-138KPro-example 固定于 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0。原板项目 `cam2hdmi_alt/cam2dvi/cam2dvi.gprj` 使用器件 GW5AST-LV138FPG676AES，顶层 `top`，启用 `TMDS_60HZ.sdc`。该文件把 `clk_x1` 绑定到 `u_ddr3/gw3_top/u_ddr_phy_top/fclkdiv/CLKOUT`。DDR3 公开网表 `DDR3MI_400M.vo` 中，板级实例内的分频器使用一个带斜杠的转义 Verilog 实例名。[固定工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

## 验证结果

- 独立对照从原始公开网表提取完整的 `CLKDIV` 实例与 `DIV_MODE="4"` 声明，从原始约束提取 `clk_x1` 声明。测试顶层提供 2.5 ns 时钟和两个寄存器，并将数据输入延时约束关联到 `clk_x1`。基线报告找不到时钟目标和输入延时所引用的时钟，Strict CDC 返回 5。
- 候选把 `clk_x1` 绑定到实际 `CLKOUT`，按原始约束从 `mem_clk` 派生 10 ns 时钟。两个寄存器均归域，0 条跨域路径、0 错误、0 警告，Strict CDC 返回 0。
- 解析器单测覆盖精确匹配、大小写选项、直接物理层次优先及多别名歧义；引擎单测覆盖 Gowin 项目配置和生成时钟关系。其他 SDC 查询按既有匹配规则处理。
- macOS 15.3.1 arm64，Apple Clang 17.0.0，Qt 6.8.3。Debug CLI 723 项及 Release Qt 737 项 CTest 全部通过。
- 此次验证覆盖分频器和约束绑定。整板仍需导入 DDR3 PHY；公开 DDR3 网表还有 10 种未支持的原语。

## 复现入口

```sh
ctest --test-dir build/macos-cli -R 'Gowin pin aliases|Original Gowin DDR3' --output-on-failure
ctest --test-dir build/macos-cli --output-on-failure --no-tests=error --parallel 5
ctest --test-dir build/macos-gui --output-on-failure --no-tests=error --parallel 5
bash tools/ci/sv-corpus.sh build/macos-gui/bin build/corpus-sv
bash tools/ci/vhdl-corpus.sh build/macos-gui/bin build/corpus-vhdl
```
