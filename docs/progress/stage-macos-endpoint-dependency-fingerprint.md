# 为端点路径指纹保留实际位依赖

基线为本地提交 `475dbe8`，OpenCDC 0.96.1、Strict CDC 策略 144。最小工程给两位捕获寄存器声明明确的端点例外。将位 0 的一个发射依赖从 `sent[2]` 改成 `sent[1]` 后，发射位首尾与捕获位范围相同。基线给两版相同指纹，旧豁免仍覆盖改线后的 CDC-003，Strict CDC 只剩项目策略阻断。

策略 145 为被端点例外保留的总线数据路径逐位记录依赖。每个捕获位使用实际 HDL 标识，并绑定到发射位集合。指纹仍包含时钟与边沿。若实际发射依赖不能与分析得到的范围核对，路径在报告中标明，按指纹匹配的豁免只使用已核验的依赖。旧版总线端点指纹需要按新报告重新核对。

九个 CLI 场景覆盖稀疏发射位、只调整表达式顺序、交换捕获位连线、标量捕获宽总线、稀疏输入时钟分组以及豁免匹配。原连线的豁免命中一次，改线后命中零次。最小工程新增了对同范围不同实际连线的识别，CDC-003 的路径保留。单元测试额外核对具有相同标识但位依赖未经核验的报告项。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0，板级工程器件为 `GW5AST-LV138FPG676AES`。保持原始 DVI TX 网表和 Gowin 原语。临时 `cam2dvi_tx` 封装增加一个由 `pixel` 捕获的诊断寄存器。原接法异或 `data_p[2]` 和 `data_p[0]`，第二种接法在相同首尾范围内加入 `data_p[1]`。保留原输入延时，启用 `assume_sync`，并给探针加入以下端点例外。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
set_false_path -from [get_clocks serial] -to [get_pins probe_reg/D]
```

基线和候选都报告一条从 `tx.serial_data` 到 `probe` 的异步路径，Strict CDC 均返回 3。基线两种接法的指纹相同。候选为两种接法生成了不同指纹。用候选生成的原接法指纹添加同一豁免，原接法命中一次，改线后命中零次并保留路径违规。报告采用 DVI TX 接口模型。

109 个固定 SystemVerilog 和 VHDL 工程配置完成基线对比。诊断、时钟分析、跨域报告、验收结论和建议 SDC 均一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

本机使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 构建启用警告即错误。专项 CLI 和指纹豁免单元测试通过，本机 CTest 共 934 项通过。

只读挂载 DMG 后，通过包内 CLI、Cocoa 界面和 HTML 报告复核九个专项场景。完整解包 TGZ 后，复核原始总线接法。两包均核对 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^unit\.A fingerprint waiver requires verified endpoint dependencies$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/endpoint-dependency-fingerprint-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/endpoint-dependency-fingerprint-packages"
```
