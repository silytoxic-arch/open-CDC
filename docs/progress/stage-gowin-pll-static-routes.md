# Arora V PLL 静态时钟路径

基线为 PR #20 的 `2b4703db996c9ebd16d6db3ae4b61fff9991e265`。版本为 0.96.1，Strict CDC 使用策略版本 2。

## 时钟来源与周期

- 按 Gowin UG306 §5.1 区分内部反馈的 VCO、分频前输入旁路和分频后直接旁路。直接旁路的周期等于参考时钟周期。分频前旁路使用输入周期与输出分频系数的乘积。通道 4 的级联使用 ODIV6 分频后的时钟，即使通道 6 自己的输出选择直通。[Gowin UG306](https://cdn.gowinsemi.com.cn/UG306E.pdf)
- 基线把最小用例的四个输出识别为独立时钟，报告四条未知关系跨域，Strict CDC 返回 5。候选识别同一参考时钟下的 110 ns、20 ns、40 ns 和 20 ns 输出，跨域路径数为零，Strict CDC 返回 0。用例换为独立的第二参考时钟后仍报告指定的异步跨域。补充核对使用独立的有理数计算验证七个通道、三类直接路径、级联与分频边界，共 26 组静态配置。
- 路径选择参数和常量函数使用一致的整数类型。Debug 构建覆盖 Gowin 生成的一位、两位 `defparam`，并使用此构建完成原始 Cam2DVI 网表回归。
- 使用动态分频、扩频、外部反馈下的 VCO 或无效分频值时，输出没有推定周期或根时钟。分析检测到使用该时钟或 SDC 为该输出声明时钟时报告 `CLK-VENDOR-UNVERIFIED`。零跨域用例仍由 Strict CDC 的分析告警阻断。硬件相位、占空比、锁定和反馈环路需要单独验证。

## 工程回归

- 固定 Cam2DVI 公开输入为 Sipeed `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，器件 GW5AST-LV138FPG676AES。使用原板工程、综合设置、SDC 及两份公开网表。报告 20 个时钟、7,006 个已归域寄存器、290 条路径及 13 项违规。两处禁用状态的 `SSC_EN` 由模型识别，少两项未建模参数诊断。其余整板验收缺口仍报告。[固定工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)
- 对比 107 个既有工程配置的 CDC 判断、归域、诊断与寄存器数据，时钟及路径结果一致。原始 OV5640 工程少两项禁用状态的 `SSC_EN` 诊断。该工程与 Cam2DVI 报告中的临时 PLL 模型文件及源码行号随模型更新。
- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3。Debug CLI 的 727 项和 Release Qt 的 741 项 CTest 全部通过。

```sh
ctest --test-dir build/macos-cli --output-on-failure --no-tests=error --parallel 5
ctest --test-dir build/macos-gui --output-on-failure --no-tests=error --parallel 5
bash tools/ci/sv-corpus.sh build/macos-gui/bin build/corpus-sv
bash tools/ci/vhdl-corpus.sh build/macos-gui/bin build/corpus-vhdl
bash tools/ci/intel-rx-corpus.sh build/macos-gui/bin build/intel-rx
```
