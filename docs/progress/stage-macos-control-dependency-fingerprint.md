# 按实际寄存器控制依赖核对指纹豁免

基线为本地提交 `929ec50`，OpenCDC 0.96.1、Strict CDC 策略 149。最小工程的控制寄存器和接收寄存器由独立异步时钟驱动。把使能从 `sent[0]` 改为 `sent[1]` 或反转使能极性，基线仍给出 `6a785dbc64107064`。同步复位输入换位、极性反转或把复位值从 0 改为 1 后，基线仍给出 `0a828ed6332e2536`。沿用原指纹豁免时，以上改动均命中一次，Strict CDC 返回 0。

策略 150 的使能和同步复位指纹绑定实际控制源位、被控寄存器位范围、直接反相或末级组合运算。同步复位还核对有效电平、四态条件和各目的位的复位值或保持操作。无法核验的控制依赖保留在报告中，按指纹匹配的豁免失效。已有使能和同步复位指纹豁免需按新报告重新审查。

21 个专项场景核对了使用原豁免、等价别名、换位、反相、稀疏位集合内改线、异或项重排、末级运算变化、单比特和向量复位值，以及超过追踪上限的 8,193 位归约控制。使用候选生成的原指纹时，原接法及已核对的等价改写命中一次并通过，改变控制依赖后命中零次并返回 3。超出追踪上限的路径用相同指纹申请豁免时也命中零次。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 的固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`。仓库根许可证为 Apache-2.0，器件为 `GW5AST-LV138FPG676AES`。保留原 DVI TX 网表、Gowin 原语和像素域输入延时。临时 `cam2dvi_tx` 封装加入像素时钟驱动的翻转寄存器 `probe`，分别以 `data_p[2]` 和 `data_p[1]` 作为使能。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
create_clock -name serial -period 2.6936 [get_ports serial]
set_clock_groups -asynchronous -group serial -group pixel
```

基线对两种接法均报告从 `cam2dvi_tx.tx.serial_data` 到 `cam2dvi_tx.probe` 的使能跨域，两者指纹同为 `2d2202fce20580a3`。候选分别生成 `5d3ccf11a1150f8c` 和 `3403a9938728da42`。使用原接法的新指纹豁免时，原接法命中一次，换位后命中零次。工程其余违规在两种接法中均继续阻断 Strict CDC。

对比 109 个固定 SystemVerilog 和 VHDL 工程配置。18 个配置中的 2,478 条控制跨域更新了指纹，验收结论、路径分类、时钟分析、诊断和建议 SDC 均一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。使用 CLI 写入同步复位豁免时，原接法通过，复位值改变后命中零次并返回 3。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.8.3。Release 构建启用警告即错误。934 项本机 CTest 全部通过。

只读挂载 DMG 后，通过包内 CLI、Cocoa 界面和 HTML 复核 21 个专项场景。完整解包 TGZ 后复核同步复位值改变时的阻断。两包验证 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/control-dependency-fingerprint-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/control-dependency-fingerprint-packages"
```
