# 按时钟对和边沿核对寄存器路径豁免

基线为本地提交 `1e155b0`，OpenCDC 0.96.1、Strict CDC 策略 148。最小工程中，`top.sent` 通过 A 时钟发射，`top.captured` 通过 B 时钟捕获。在寄存器名和数据连线保持一致时，基线对改用 C 时钟、翻转发射沿、翻转捕获沿或增加第二个异步捕获时钟的版本仍给出同一指纹 `bd309c5aa349559d`。沿用原豁免时，以上版本的 Strict CDC 均返回 0。

策略 149 将寄存器数据、使能和同步复位路径的指纹绑定到该报告行覆盖的时钟对、边沿及关系。聚合行列出这些时钟对。单列的时序待核验路径各有独立标识。时钟对集合按名称和边沿规范化，同一集合的成员顺序变化保留指纹。总线数据路径继续核对实际位依赖。已有相应的寄存器路径指纹豁免需按新报告重新审查。

最小工程原接法的新指纹为 `b84dc4e8a72b4553`。增加第二个捕获时钟后生成 `2615d68d08762d48`，将捕获时钟表达式从 `b | c` 改成 `c | b` 后仍沿用这个新指纹。原接法的指纹豁免命中一次并返回 0，拓展时钟范围后命中零次并返回 5。16 个专项场景覆盖了发射和捕获时钟、边沿变化、集合重排、旧指纹，以及总线数据、使能和同步复位路径。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 的固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`。仓库根许可证为 Apache-2.0，器件为 `GW5AST-LV138FPG676AES`。保留原 DVI TX 网表、Gowin 原语和像素域输入延时。临时 `cam2dvi_tx` 封装以串行时钟把 `data_p[0]` 采入 `serial_sample`，再用像素时钟的上升沿或下降沿采入 `probe`。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
create_clock -name serial -period 2.6936 [get_ports serial]
set_clock_groups -asynchronous -group serial -group pixel
```

基线对两种捕获沿都给出指纹 `048bc9c2e4826e90`。候选分别生成 `17f9d7d85ae05be2` 和 `075e91414615df9f`。用上升沿的新指纹作同一豁免，上升沿命中一次，下降沿命中零次。工程原有的其他违规在两种接法中均继续阻断 Strict CDC。

对比 109 个固定 SystemVerilog 和 VHDL 工程配置。65 个配置的 8,603 条寄存器数据或控制跨域更新了指纹。验收结论、路径分类、时钟分析、诊断和建议 SDC 均一致，两版均报告 2,856 条 `CDC-UNDRIVEN`。固定语料没有触发新的聚合时钟对备注，专项工程在 JSON 和 HTML 中核对了完整列表。另通过 CLI 实际写入豁免，原接法通过验收，增加捕获时钟后返回 5。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.8.3。Release 构建启用警告即错误。更新了豁免教程中的示例指纹，934 项本机 CTest 全部通过。

只读挂载 DMG 后，通过包内 CLI、Cocoa 界面和 HTML 复核 16 个专项场景。完整解包 TGZ 后复核新增捕获时钟时的阻断。两包验证 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/clock-pair-fingerprint-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/clock-pair-fingerprint-packages"
```
