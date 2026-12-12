# 向量逻辑与归约的固定结果

基线为本地提交 `accd699`，OpenCDC 0.96.1、Strict CDC 策略 39。基线在缩减用例中报告 6 条跨域路径、4 条无驱动诊断和 1 个未解析时钟的寄存器。

策略 40 将向量逻辑 `&&`、`||`、`!` 与按位归约 `&`、`|`、`^` 纳入同一个常量求值器。归约与门的零位及归约或门的一位可以证明整个结果。只有二值结果才能裁剪数据依赖或用作固定时钟与复用选择。动态向量时钟沿用现有的保守追踪。

固定用例保留 3 条路径。含 X 的动态归约仍保留 `q_live` 的依赖，两个已确定选择的复用仍保留选中数据。4 条无驱动诊断消失，原先未解析的归约时钟按固定零值报告。正反例涵盖高阻和未知输入、仍可到达的动态输入以及 8,192 位数据。

Icarus Verilog 13.0 的 RTL 仿真在发射值为零与一时，分别观察到 `q_live=x` 和 `q_live=1`。五个被固定的输出均为 `01100`，两个选中的数据输出分别跟随零和一，停钟寄存器在两次采样中均未改变。

Xilinx FIFO 模型的 `data_valid` 是占位电平。固定值查询在未确认的厂商模型输出处停止，门控时钟和写使能下的数据路径均保留。依赖图复用时钟分析已查证的寄存器控制电平。Gowin 与 Xilinx 的 `VCC`、`GND` 和 Lattice 的 `VHI`、`VLO` 已标记真实固定输出。Cam2DVI 的同步器识别继续使用高低电平原语，Liron 的 ROM 继续使用 `VLO` 禁止写入。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 使用警告即错误，901/901 项 CTest 通过。
- 按语料脚本固定的版本和目标对比 109 个真实工程配置。忽略策略版本后，分析字段与严格验收结论一致，`CDC-UNDRIVEN` 总数均为 2,857。Liron 原有的 29 条无源时钟域连接保留。
- 102,378 寄存器基准中，两版的 17,788 条跨域路径和规则计数一致。两版各执行三次，耗时中位数分别为 0.853 秒与 0.900 秒，峰值 RSS 分别为 399.6 MB 与 403.7 MB。
- 1,023,456 寄存器基准中，两版的 177,745 条跨域路径和规则计数一致。两版各执行一次，耗时分别为 26.65 秒与 25.69 秒，峰值 RSS 分别为 2,925.1 MB 与 2,933.2 MB。
- arm64 DMG 和 tar.gz 已通过 SHA-256 校验。已验证 DMG 本地临时签名与原生 Cocoa GUI。包内两份 CLI 对正反例给出一致的结果。Cam2DVI 默认 60 Hz 整板报告与策略 39 一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/vector-boolean-packages"
```
