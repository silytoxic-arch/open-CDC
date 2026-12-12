# 核验整组输出跨域豁免

基线为本地提交 `726985a`，OpenCDC 0.96.1、Strict CDC 策略 146。最小工程以外部异步时钟 `R` 采样两位输出。将 `out[0]` 的一处发射依赖从 `sent[2]` 改为 `sent[1]`，其余位、驱动寄存器及两端时钟保持一致。基线为两种接法给出同一个指纹 `ff293bb4d5fc2770`。改线后，基线仍接受原指纹豁免。只选择 `top.out[0]` 的名称豁免也覆盖了整组。两次误验收均返回 0。

策略 147 的输出指纹绑定报告组中的实际驱动位到端口位的映射、两端时钟与边沿、适用的输出转换和时序检查。名称豁免中，填写的源端选择器必须匹配组内全部驱动，填写的目的端选择器必须匹配组内全部端口位。超过组合锥追踪上限的组保留在报告中。JSON 的 `fingerprintVerified` 标识该组能否按指纹豁免，HTML 和桌面详情也会提示未核验的依赖。桌面豁免对话框列出本次豁免涵盖的全部端口位。

候选为原接法和改线接法分别生成 `9dbf43db0cf3ab3a` 和 `320f5d22e6757eb7`。新指纹豁免仅在原接法命中一次，Strict CDC 返回 0。改线版本沿用旧指纹或只选择一个输出位时均命中零次，Strict CDC 返回 5。已有输出指纹豁免需按新报告重新审查，名称豁免以整组覆盖为准。

13 个 CLI 专项场景覆盖了表达式重排、总线内改线、单端口位与单驱动选择器、覆盖整组的名称豁免、预期时钟和检查的变化，以及 8,193 位组合锥无法核验时的指纹豁免。现有单端口名称豁免和桌面添加指纹豁免另有专项测试。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 的固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`。仓库根许可证为 Apache-2.0，器件为 `GW5AST-LV138FPG676AES`。保留原 DVI TX 网表、Gowin 原语和像素域的输入延时。在临时 `cam2dvi_tx` 封装中增加组合诊断输出 `probe`，两种接法分别采用 `data_p[2] ^ data_p[0]` 和 `data_p[2] ^ data_p[0] ^ data_p[1]`。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
create_clock -name serial -period 2.6936 [get_ports serial]
set_clock_groups -asynchronous -group serial -group pixel
set_output_delay -clock pixel 0 [get_ports probe]
```

基线两种接法都报告从 `cam2dvi_tx.tx.serial_data` 到 `cam2dvi_tx.probe` 的一条异步输出跨域，指纹同为 `f1ecc639d8425646`。候选分别生成 `f61d992b1467ff7b` 和 `cf818756e5d4f1d8`。用原接法的新指纹作同一豁免，原接法命中一次，改线后命中零次。工程原有的寄存器跨域在两种接法中均继续阻断 Strict CDC。

对比 109 个固定 SystemVerilog 和 VHDL 工程配置。3 个 BrianHG-DDR3 配置的 12 组输出跨域更新了指纹。按约束位置逐项核对后，这些配置的诊断差异仅为相应指纹。全部配置的验收结论、跨域分类、时钟分析和建议 SDC 一致，两版均报告 2,856 条 `CDC-UNDRIVEN`。另用 CLI 的 `waive` 命令实际写入输出豁免，原接法通过验收，改线后返回 5。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.8.3。Release 构建启用警告即错误。934 项本机 CTest 全部通过。

只读挂载 DMG 后，通过包内 CLI、Cocoa 界面和 HTML 复核全部 13 个输出场景。完整解包 TGZ 并复核改线后指纹豁免的拒绝。两包验证 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/output-waiver-scope-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/output-waiver-scope-packages"
```
