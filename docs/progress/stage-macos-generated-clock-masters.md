# 验证生成时钟的主时钟

基线为本地提交 `90d7ebb`，构建 OpenCDC 0.96.1。在两个独立时钟驱动同一时钟复用器的用例中，旧版在省略 `-master_clock` 时选择第一个时钟。显式指定未到达源引脚的时钟时，旧版也会建立主从关系。向 `-master_clock` 传入两个时钟的集合时，旧版只读取第一个。三个用例都曾通过 Strict CDC。

Strict CDC 策略 **12** 追踪指定源引脚接收的所有时钟。源上只有一个时钟时可省略 `-master_clock`。显式选择支持时钟名称和普通时钟集合。使用 `get_clocks -of_objects` 时只查询已知时钟连接。所选对象须解析为一个时钟，并出现在指定源引脚的候选中。错误声明会报告约束位置，派生周期保持未知。源查询的结果需为一个位，空的 quiet 查询也会阻断验收。涉及属性筛选或派生展开的延迟查询仍用于建域后的约束，生成时钟自身的主时钟选择要求可在建域期间解析。[AMD create_generated_clock](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/create_generated_clock?contentId=K2ApjTfbUQ2SzVIT~zx5SA)

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release CTest **848/848** 通过。两个正例均从 13 ns 时钟 B 推导出 26 ns。负例覆盖未选定主时钟、多选主时钟、指定不可达主时钟、多位源、以数据端口查询主时钟和空的 quiet 源查询。
- Sipeed Cam2DVI 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，Apache-2.0。工程器件为 `GW5AST-LV138FPG676AES`，顶层 `top`，使用板级 `TMDS_60HZ.sdc` 和已验证的帧缓冲、DDR3 网表。原工程的 **20 个时钟、7,006 个归域寄存器、226 条 CDC 路径**逐项一致。第 13 行的 `clk_x1` 仍从 `mem_clk` 得到 10 ns。在临时副本中把主时钟改为 `clk` 后，旧版报告 80 ns，新版在第 13 行报告不可达并保留未知周期。[Cam2DVI 原始 SDC](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi/src/TMDS_60HZ.sdc#L13)

- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**。时钟、展开、CDC 和 Strict CDC 判定逐项一致，`CDC-UNDRIVEN` 均为 2,860 条。5 个配置的诊断仅有排序差异。
- 在只读挂载的 arm64 DMG 中复测八个正反例。CLI 与归档包的报告除运行时间外逐项一致，Qt 显示相同验收结果。另复核 Cam2DVI 原工程和主时钟错误变体、Template_MiSTer，以及同一输入口的两个工作模式。重复引用同一主时钟只计一次。两个安装包均通过 SHA-256 校验，应用通过本地 ad hoc 签名校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/generated-master-packages"
```
