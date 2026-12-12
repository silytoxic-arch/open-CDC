# Cam2DVI 视频帧缓冲网表

基线为 PR #17 的 `5b5123199dccb5bfb6fc179ea1a3e882f84a53b7`，版本 0.96.1，Strict CDC 策略版本 2。

## 固定输入和原语

Sipeed TangMega-138KPro-example 固定于 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0。原始项目 `cam2hdmi_alt/cam2dvi/cam2dvi.gprj` 的器件为 GW5AST-LV138FPG676AES，顶层为 `top`，启用 `TMDS_60HZ.sdc`。验证直接读取 `Video_Frame_Buffer_Top.vo`，独立用例以 `Video_Frame_Buffer_Top` 为顶层，并用测试 SDC 声明摄像头、DMA 和视频三个异步时钟域。[固定工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

公开网表使用 8 个 2 位写、32 位读的 SDPB 将数据从摄像头传给 DMA，另有 8 个 32 位写、32 位读的 SDPB 将数据从 DMA 传给视频域。模型按地址对齐和字节使能建立相应存储依赖，保留旁路、输出寄存和复位控制。Gowin 模式也绑定 CFU 查找表、整数进位及四种带使能的触发器。[Gowin CFU UG288](https://cdn.gowinsemi.com.cn/UG288E.pdf) · [B-SRAM UG285](https://cdn.gowinsemi.com.cn/UG285E.pdf) · [帧缓冲 IPUG769](https://www.gowinsemi.com/upload/database_doc/2715/document/683133e3333bc.pdf)

## 验证结果

- 基线独立网表报告 357 次无法解析的原语实例。候选将 641 个寄存器全部归域，原始 HDL 分析为 0 错误、0 警告，共报告 201 条路径。存储体跨域包括摄像头到 DMA 的 128 条 2 位路径和 DMA 到视频的 32 条 8 位路径。
- 存储体路径被识别为受使能数据交叉。Strict CDC 返回 5，保留 160 条未验证协议路径和一个未建模的 `GSRI` 连接。仿真覆盖原语行为，板级全局复位和握手协议仍需独立证据。
- Icarus Verilog 13.0 验证 2 位到 32 位的合并、32 位到 2 位的分拆、字节写屏蔽、片选、两种读取方式、复位、触发器使能和原网表采用的两个 ALU 模式。
- macOS 15.3.1 arm64，Apple Clang 17.0.0，Qt 6.8.3。Debug CLI 721 项和 Release Qt 735 项 CTest 全部通过。引擎单测分别检查数据、使能及两类复位跨域，也验证 Gowin 模式和原语参数的边界。
- 在单独的板级工程配置中显式选择原始帧缓冲 `.vo`，其余 HDL 和约束沿用原板。前端错误降至 1 项，为受保护的 DDR3 PHY 模块 `~GW_DDR3_PHY_MC.DDR3MI`。该配置仍在前端停止。

## 复现入口

```sh
bash tools/ci/gowin-frame-buffer-netlist.sh build/macos-gui/bin build/frame-buffer build/corpus-sv/TangMega-138KPro-example
iverilog -g2012 -s netlist_cells_tb -o build/gowin-netlist-cells.vvp src/frontend/primitives/gowin.v tests/reference/gowin-netlist-primitives/netlist_cells_tb.v
vvp build/gowin-netlist-cells.vvp
ctest --test-dir build/macos-cli --output-on-failure --no-tests=error --parallel 5
ctest --test-dir build/macos-gui --output-on-failure --no-tests=error --parallel 5
bash tools/ci/sv-corpus.sh build/macos-gui/bin build/corpus-sv
bash tools/ci/vhdl-corpus.sh build/macos-gui/bin build/corpus-vhdl
```
