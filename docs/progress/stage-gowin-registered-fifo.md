# Cam2DVI FIFO 读输出寄存器

基线为 PR #15 的 `3b6ba82a6c2e0bb27a97f1ce19ed0ac6f575dc43`，版本 0.96.1，Strict CDC 策略版本 2。

## 原始输入与独立证据

Sipeed TangMega-138KPro-example 固定于 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`。仓库根许可证为 Apache-2.0。完整项目是 `cam2hdmi_alt/cam2dvi/cam2dvi.gprj`，顶层 `top`，器件 GW5AST-LV138FPG676AES，启用原始 `TMDS_60HZ.sdc`。独立验证只引入原始 FIFO 源和 IPC，另用测试顶层与明确声明异步关系的两个时钟。原始生成文件由测试从固定提交读取。[固定输入](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

FIFO 为 4,096 × 16，使用 `IMPL=0`、`OUTPUT_REG=true` 和 `RDEN_CTRL=true`。公开的布局布线后网表中，四组 SDPB 均使用 `READ_MODE=1`，由 `RdClk` 驱动。其 `CEB` 和 `OCE` 共享实现 `RdEn & !Empty` 的 LUT。13 位 `Rnum` 由 `RdClk` 寄存。用户指南分别给出了标准读取、启用输出寄存器、同时启用读使能控制的时序。[Gowin FIFO IPUG105](https://www.gowinsemi.com/upload/database_doc/2574/document/68dc39a49d8ad.pdf) · [Gowin B-SRAM UG285](https://www.gowinsemi.com/upload/database_doc/6/document/5b5852bfdb1b1.pdf)

## 分析与仿真

- 基线独立工程因 `OUTPUT_REG` 退出 1，CDC 数据不可用。候选解析 2 个时钟，18 个寄存器全部建域，报告 7 条路径。FIFO 内部有 5 条已同步路径，包括存储体到读数据级的异步 FIFO 路径。顶层故意用写时钟采样 16 位 `Q` 和 13 位 `Rnum`，各产生一条违规。Strict CDC 返回 3。
- 单元测试从写时钟域驱动读请求。只有配置了读使能控制的输出级报告从该请求到输出级使能的交叉。另覆盖未配置输出寄存器却要求读使能控制、未知的注册输出存储类型及已有未加输出寄存器的标准 FIFO。
- Icarus Verilog 13.0 从两份生成的 CDC 参考模型运行时序用例。首个输出晚一级。暂停后，未配置读使能控制的路径在下一个读时钟输出末字，受控路径保留先前数据并在下一批有效读出时交付末字。测试还覆盖空读屏蔽和读时钟边沿前的复位清零。
- 完整板级工程已识别 FIFO。仍有 7 项错误，涉及 DVI TX 的 `RX_CLOCK_IN_FREQUENCY`、DVI TX / 帧缓冲 / DDR3 PHY 的受保护模块和各模块封装中的 `GSR`。整板 CDC 分析仍不可用。模型覆盖 FIFO 的 CDC 端口依赖，物理实现等价性需要独立证据。

## 本地回归与交付候选

- macOS 15.3.1 arm64，Apple Clang 17.0.0，Qt 6.8.3。Debug CLI 720 项、Release Qt 734 项 CTest 全部通过。新生成模型在两种输出模式下均通过 Icarus Verilog 13.0 仿真。改动的厂商模型编译单元经 ASan、UBSan 插桩后通过固定 FIFO 用例。
- 逐项对比 107 项已有工程配置的退出码、诊断、建域、设计层次及 CDC 报告。已有配置的分析结果一致。另通过 49 项 VHDL 工程用例和独立 Intel Arria V RX 四通道用例。
- CPack 生成 arm64 DMG 和 TGZ。DMG 校验通过，从只读挂载的包运行 CLI，固定 FIFO 用例按预期检出两条跨域违规。校验包内应用签名后，原生 Qt 界面完成分析并跳到验证顶层源码。TGZ 已核对 CLI、应用和文档入口。

## 复现入口

```sh
bash tools/ci/gowin-fifo-registered.sh build/macos-gui/bin build/gowin-fifo-registered
bash tests/reference/gowin-fifo-output/run.sh build/macos-gui/bin build/gowin-fifo-registered build/gowin-fifo-sim
ctest --test-dir build/macos-cli --output-on-failure --no-tests=error --parallel 5
ctest --test-dir build/macos-gui --output-on-failure --no-tests=error --parallel 4
bash tools/ci/sv-corpus.sh build/macos-gui/bin build/corpus-sv
bash tools/ci/vhdl-corpus.sh build/macos-gui/bin build/corpus-vhdl
bash tools/ci/intel-rx-corpus.sh build/macos-gui/bin build/intel-rx
cpack --config build/macos-gui/CPackConfig.cmake -C Release -B build/packages
```
