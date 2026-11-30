# Gowin FIFO 占用量接口

基线为 PR #12 的 `9d1600630f54936798d3e145ea43ab0b5778751f`，版本 0.96.1，Strict CDC 策略版本 2。

## 原始输入与独立证据

- Sipeed TangMega-138KPro-example 固定于 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`。仓库根目录的许可证是 Apache-2.0。测试运行直接检出原始工程、IPC 和厂商生成文件。新增用例使用 `audio/audio_music/audio_music.gprj`、`top` 和 GW5AST-LV138FPG676AES。工程包含原始引脚 `.cst`，没有时序约束文件。[固定音频工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/audio/audio_music) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)
- 对照了原始生成参数和 IPC。音频工程的深度索引 9 对应 1,024 个条目，另两份 IPC 的索引 11 和 4 分别对应 4,096 和 32 个条目。检查公开的布局布线后网表，确认音频工程的 `Wnum[10:0]` 均由 `WrClk` 寄存，`Almost_Empty` 由 `RdClk` 寄存。摄像头转 HDMI 工程的 `Rnum[12:0]` 均由 `RdClk` 寄存。[摄像头转 HDMI FIFO](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi/src/fifo_top) · [Gowin IPUG105](https://www.gowinsemi.com/upload/database_doc/2574/document/68dc39a49d8ad.pdf)

## 分析结果

- 原始音频工程基线退出码为 1，`COUNT_W` 未建模，CDC 阶段不可用。候选完成分析，78 个寄存器全部建域，3 个时钟和 6 条路径，包含 2 条已同步的 FIFO 复位路径及 4 条其他复位风险。普通分析退出码为 0。Strict CDC 退出码为 5，阻断原因包括 4 条风险路径和 1 个被排除的源。
- 原有 OV5640 实例的 FIFO 深度从 8,192 修正为 16,384。原始公开网表的写指针含第 14 位，与 15 位指针一致。报告中的两条 Gray 指针路径从 14 位修正为 15 位。7 条路径的标识、端点、时钟对和状态一致，时钟数据和 CDC 统计一致。[固定 OV5640 工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/dvp_rgb/ov5640_480_272)
- 单元用例按位置连接 FIFO 端口，在对侧时钟各用一级寄存器采样写计数、读计数和近空标志。两条计数路径为 11 位，近空为 1 位，各自报告缺少有效同步。测试会拒绝 IPC 与公开封装不符的位宽、不匹配的时钟接线、额外模块和不支持的阈值。
- macOS Apple Silicon 的 Debug CLI 通过 717/717 项 CTest，Release Qt 通过 731/731 项。Verilog 和 SystemVerilog 工程语料通过 60 个配置，VHDL 语料通过 49 个配置。与基线逐项比较 106 个原有工程配置，其中 105 个配置的退出码、诊断、阶段、时钟和完整 CDC 数据一致。OV5640 的已知修正见上文。Arria V RX 保留四个独立恢复时钟的通道路径。
- macOS arm64 候选 DMG 通过映像和应用签名完整性校验。直接从只读挂载的映像运行 CLI 和 Cocoa GUI 分析原始音频工程，均返回 6 条路径，GUI 可以定位到源码。DMG 的 SHA-256 为 `c3f49b08970dadd821944575287160ea755e78e5beaed7d76be6f356d5bc84e1`。

支持范围是 FIFO 3.0 独立时钟、等宽、标准读取、同步释放复位、可选读写计数及单一常量近空阈值。该模型用于 CDC 依赖分析。输出寄存选项、异宽读写、近满标志、动态与双阈值、ECC 和实现时序验证仍在覆盖范围之外。

## 复现

```sh
ctest --test-dir build/macos-cli -R 'Gowin (encrypted FIFO|FIFO occupancy|DVI)' --output-on-failure
ctest --test-dir build/macos-cli --output-on-failure --no-tests=error --parallel 5
ctest --test-dir build/macos-gui --output-on-failure --no-tests=error --parallel 4
bash tools/ci/sv-corpus.sh build/macos-gui/bin build/corpus-sv
bash tools/ci/vhdl-corpus.sh build/macos-gui/bin build/corpus-vhdl
```
