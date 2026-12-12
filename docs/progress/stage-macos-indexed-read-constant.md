# macOS 固定读取后的门控与时钟

基线是本地提交 `941ae38` 和 Strict CDC 策略 174，本阶段升级到策略 175。CDC 依赖图、常量求值与时钟追踪共用固定索引的证明。完整的二进制地址在模块端口和别名之间解析，求值器随后读取选中的实际位。嵌套的固定读取沿用同一次求值的循环检测与寄存器访问预算。

当读取结果为固定零时，后续与门可以排除被屏蔽的数据。读到一、地址可变或地址不可解析时，仍保留对应的真实或待核验依赖。循环地址保留组合环诊断。已证明的元素越界仍由 Strict CDC 单列阻断。索引证明最多支持 64 位，部分越界的多位选择保持保守处理。

本阶段的部分越界用例从四位向量的索引 3 开始读取两位。Icarus 捕获了一个有效位和一个未知位，当时 CDC 报告整组四位。后续修复见 [部分越界读取阶段记录](stage-macos-partial-indexed-read.md)。

固定读取用作时钟时，分析沿实际选中的输入追踪时钟和采样边沿。固定零时钟继续触发停止时钟诊断，选中的未知值保留为待核验时钟。

## 复现与回归

复现电路共用一个异域数据源。第一个实例的固定地址读到零，第二个实例读到一。基线将两个实例都报告为违规，候选只保留第二个实例的真实跨域。Icarus Verilog 13.0 连续写入一、零、一，用独立的读写时钟事件验证两个实例的采样值。

CLI 回归覆盖固定零、固定一、嵌套读取、可变地址、未知地址、固定越界、循环地址、有效下降沿、停止时钟和所选时钟为未知值。有效的门控测试同时检查真实的选择地址跨域。

369 项专项 CTest 和 995 项完整 CTest 全部通过。109 个固定 SystemVerilog 和 VHDL 工程配置的对照中，路径、时钟、诊断、验收结论、退出码和建议 SDC 一致。两版均报告 2,830 条 `CDC-UNDRIVEN`。

```sh
opencdc analyze fixed-read-gate.ocdc.json --require-clean --quiet --json gates.json
iverilog -g2012 -s testbench -o gates.vvp fixed-read-gate.v gates-tb.sv
vvp gates.vvp
```

## 原始工程

使用 CSI2Rx 提交 `582f870d31404f58fffa557459b4c0dbd9b85937` 的 `ov13850_demo`，器件 `xc7k325tffg900-2`。对照使用原始 XDC、随项目提供的 MIG 仿真网表及原始块内存 XCI。 [原始工程和许可记录](stage-macos-xci-block-memory-width.md)

两版均报告 346 条跨域路径、124 条警告和 320 条未知时钟关系跨域，时钟报告和建议 SDC 一致。原语行为和时钟关系仍需核验，原始工程的严格验收两次均以退出码 5 阻断。

```sh
opencdc analyze ov13850-netlist.ocdc.json --require-clean --quiet --json report.json --suggest-sdc suggested.sdc
```

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误，应用版本为 0.96.1。

DMG 和 TGZ 均通过完整性、签名、原生 arm64、Cocoa 严格验收、完整 CLI Strict CDC 回归和 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/indexed-read-constant-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/indexed-read-constant-packages"
```
