# 分别报告总线各位的端点例外依据

基线为本地提交 `edcd002`，OpenCDC 0.96.1、Strict CDC 策略 143。最小工程从同一源寄存器发射三条依赖到三位的 `captured`。位 0 有已确认的例外，位 1 有捕获时钟筛选仍待核验的例外，位 2 仍按项目的 `assume_sync` 策略处理。基线把位 0 和位 1 合为一条宽度为二的未知跨域，丢失位 0 的异步关系和已确认的约束。

策略 144 按实际发射沿、捕获沿和端点依据分别报告被同步推断隐藏的数据路径。最小工程得到一条已确认的异步路径和一条未知路径。两条记录各报告一个实际捕获位，CDC-003 仍按拆分前的两位总线检查。来自同一边沿组合、依据同为已确认的位仍可合并报告。不同的待核验声明分别给出对应的源位置。

总线子路径的指纹包括实际 HDL 捕获位及范围、发射位区间、时钟边沿和证据状态。专项用例用同一豁免文件分别分析原始位和移动后的位。原始位命中一次，移动后命中零次。升序声明的 `captured[9]` 与内部偏移相同的 `captured[0]` 也有不同指纹。使用旧版指纹的总线端点豁免需要按新报告重新核对。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0，板级工程器件为 `GW5AST-LV138FPG676AES`。临时工程使用原始 DVI TX 网表、语料的 `cam2dvi_tx` 封装和 Gowin 原语。保留 `pixel` 输入延时，省去其周期声明，使 `PERIOD` 筛选仍待核验，项目启用 `assume_sync`。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

```tcl
set_false_path -from [get_clocks pixel] -to [get_pins {tx/serial_data_reg[0]/D}]
set_false_path -from [get_clocks pixel -filter {PERIOD > 0}] -to [get_pins {tx/serial_data_reg[1]/D}]
```

基线在五条路径中把 `pixel_de` 到两个捕获位合为一条未知记录。策略 144 共报告六条路径，其中 `pixel_de` 到 `serial_data[0]` 为已确认的异步路径，到 `serial_data[1]` 为未知路径。两条记录各有自己的指纹，并保留 CDC-003。两版 Strict CDC 均返回 3。报告采用 DVI TX 接口模型。

109 个固定 SystemVerilog 和 VHDL 工程配置完成基线对比。诊断、时钟分析、跨域报告、验收结论和建议 SDC 均一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

本机使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 构建启用警告即错误。六个专项场景通过，本机 CTest 共 933 项通过。

只读挂载 DMG 后，通过包内 CLI、Cocoa 界面和 HTML 报告复核专项场景。完整解包 TGZ 后，复核同时含异步位和未知位的总线。两包均核对 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/endpoint-evidence-split-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/endpoint-evidence-split-packages"
```
