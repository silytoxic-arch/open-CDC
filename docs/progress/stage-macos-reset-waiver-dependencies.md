# 按完整异步复位依赖核对指纹豁免

基线为本地提交 `aef57c3`，OpenCDC 0.96.1、Strict CDC 策略 147。最小工程用 A 域寄存器 `rst[0]` 异步复位 B 域的 `q0`。在相同发射和捕获时钟下，增加接收寄存器、改用 `rst[1]`、反转复位极性或将复位值从 0 改为 1。基线为每种接法给出相同指纹 `d6670cfc7cabda91`。使用原接法的指纹豁免时，四种修改均命中一次，Strict CDC 返回 0。

策略 148 按全部接收寄存器生成异步复位组指纹。每个成员记录参与该路径的复位控制顺序、极性及实际发射位集合，还逐位记录复位时的写入值或保持操作。指纹也包含时钟和边沿。报告只预览前八个成员，指纹覆盖预览以外的成员。无法核验的动态异步加载仍留在报告中。指纹豁免不生效，桌面也不提供该路径的指纹豁免操作。已有异步复位指纹豁免需按新报告重新审查。

候选版本的基础接法指纹为 `3d532a73211370c5`。该指纹豁免仅在原接法命中一次，Strict CDC 返回 0。四种改动均生成不同指纹，命中次数为零并返回 3。CLI 额外验证重排寄存器声明、替换报告预览以外的第九个接收端、动态加载，以及已经保存的旧指纹。原有具名接收端和独立边沿的豁免用例继续检查。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 的固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`。仓库根许可证为 Apache-2.0，器件为 `GW5AST-LV138FPG676AES`。保留原 DVI TX 网表、Gowin 原语和像素域输入延时。临时封装 `cam2dvi_tx` 增加由像素时钟采样的诊断寄存器 `probe`，分别以 `data_p[2]` 或 `data_p[1]` 作其异步复位。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
create_clock -name serial -period 2.6936 [get_ports serial]
set_clock_groups -asynchronous -group serial -group pixel
```

基线对两种接法都报告从 `cam2dvi_tx.tx.serial_data` 到 `cam2dvi_tx.probe` 的异步复位跨域，指纹同为 `bc80c19751971095`。候选分别生成 `99c29611ab0e3ff9` 和 `493d1d4434c57940`。用原接法的新指纹作同一豁免，原接法命中一次，换位后命中零次。板级工程的其他违规仍使 Strict CDC 返回 3。

对比 109 个固定 SystemVerilog 和 VHDL 工程配置。71 个配置中的 665 条异步复位路径更新了指纹。验收结论、路径分类、时钟分析、诊断和建议 SDC 均一致，两版均报告 2,856 条 `CDC-UNDRIVEN`。另用 CLI 的 `waive` 命令写入复位豁免，原接法通过，扩展接收端后返回 3。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.8.3。Release 构建启用警告即错误。934 项本机 CTest 全部通过。

只读挂载 DMG 后，通过包内 CLI、Cocoa 界面和 HTML 复核全部 12 个复位场景。完整解包 TGZ 后，再用包内程序验证新增接收端时旧豁免被拒绝。两包验证 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/reset-waiver-dependencies-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/reset-waiver-dependencies-packages"
```
