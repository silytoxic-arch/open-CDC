# 按实际位依赖匹配总线路径豁免

基线为本地提交 `5cc696a`，OpenCDC 0.96.1、Strict CDC 策略 145。默认 `report` 模式下，最小工程将一个发射依赖从 `sent[2]` 改成 `sent[1]`，路径两端的寄存器名、总线宽度和位范围相同。基线给两种接法相同指纹 `bd309c5aa349559d`。改线后原豁免仍命中一次，Strict CDC 返回 0。

策略 146 为源端或捕获端包含总线的常规寄存器数据路径记录每个捕获位的实际发射位集合、两端时钟和边沿。常规路径使用现有组合锥追踪上限。超出上限的路径保留在报告中并标明位依赖未经核验，无法按指纹豁免。现有常规总线指纹豁免需结合新报告重新审查。普通标量到标量路径及策略 145 已按端点依赖计算的路径沿用各自原有指纹格式。

CLI 在 `report` 和 `assume_sync` 下核对了表达式重排、区间内发射位变化、捕获位交换、标量捕获总线、稀疏输入和豁免。默认模式还核对仅由异步时钟组确定的跨域，以及标量到标量指纹。另用 8,193 位归约异或触发追踪上限，验收拒绝命中同一标识的豁免。最小工程中，新豁免在原接法命中一次，Strict CDC 返回 0。将同一豁免用于改线后的工程时命中零次，Strict CDC 返回 3。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`。仓库根许可证为 Apache-2.0，板级工程器件为 `GW5AST-LV138FPG676AES`。保留原 DVI TX 网表、Gowin 原语和输入延时。在临时 `cam2dvi_tx` 封装中加一个由 `pixel` 捕获的诊断寄存器。两种接法分别使用 `data_p[2] ^ data_p[0]` 和 `data_p[2] ^ data_p[0] ^ data_p[1]`，均使用 `report` 和以下约束。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
set_false_path -from [get_clocks serial] -to [get_pins probe_reg/D]
```

两种接法均报告七条跨域，其中一条从 `tx.serial_data` 到诊断寄存器。基线两种接法给该路径相同指纹 `5ec6f86f67656e5c`。策略 146 分别生成 `d3db9e2a11899191` 和 `7a1736fe6f6f92b6`。用原接法的新指纹添加同一豁免，原接法命中一次，改线后命中零次。DVI 工程在两种接法下均有其他验收阻断项。

对比 109 个固定 SystemVerilog 和 VHDL 工程配置。65 个配置中的 4,551 条路径更新了指纹，480 条路径新增位依赖待核验提示。验收结论、路径分类、时钟分析、诊断和建议 SDC 均一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。以基线约束运行的 TAXI ADM PCIe 9V3 工程完成分析，277 条路径更新指纹，24 条路径新增位依赖待核验提示。

## 本地 macOS 构建与验证

本机使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 构建启用警告即错误。专项 CLI 测试通过，本机 CTest 共 934 项通过。

只读挂载 DMG 后，通过包内 CLI、Cocoa 界面和 HTML 报告复核 14 个默认模式场景。完整解包 TGZ 后复核原始总线接法。两包均核对 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/bus-dependency-fingerprint-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/bus-dependency-fingerprint-packages"
```
