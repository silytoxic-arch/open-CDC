# 时钟复用器选择引入的捕获边沿

基线为本地提交 `63f60c4`，OpenCDC 0.96.1、Strict CDC 策略 60。RTL 复用器可在时钟输入电平不同时因选择变化触发捕获。旧版只考虑输入时钟边沿。在主时钟与同源分频时钟之间切换，以及两个输入被声明互斥的情况下，最小工程均报告零条跨域路径并通过严格验收。Icarus Verilog 13.0 确认，同源分频案例在 12 ns 因选择变化捕获了数据，主时钟相邻边沿发生在 10 ns 和 15 ns。

策略 61 为使用运行时选择、输入可区分且已有时钟覆盖的 RTL 复用器建立物理输出域，同时保留候选输入边沿供约束追踪。该域相对于输入域的默认时序关系为未知。直接使用同一输出或其别名作为时钟的寄存器共享该域。固定选择和可证明等价的同极性输入沿用原时序。显式生成时钟保留名称和声明主时钟，未经验证的复用只允许可计算的名义比例。Tcl 属性和 Quartus 的周期查询可把尚不可用的值延后到分析阶段。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，921 项 CTest 全部通过。三个此前通过的最小配置分别覆盖同源分频切换、互斥输入和显式生成时钟。新报告各保留一条未知跨域路径，同一物理域上的串联寄存器继续按同域处理。等价输入和固定选择两种配置通过严格验收。
- 对比 SystemVerilog 与 VHDL 语料的 109 个固定配置，分析诊断、时钟模型、跨域报告、严格验收判定和建议 SDC 均一致。报告中的严格验收策略编号更新为 61。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。两个包内的 CLI 为五个案例生成相同报告。DMG 的 ad hoc 签名和 Cocoa 应用通过验证。Gowin Cam2DVI 默认 60 Hz 整板保留 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/mux-edge-final-packages"
```
