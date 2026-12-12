# 反相分频的主时钟引用

基线为本地提交 `bbde964`，OpenCDC 0.96.1、Strict CDC 策略 55。旧版给反相时钟引脚的分频输出复核注释。对复现工程手写相同的 `-edges {2 4 6}` 时，引用反相寄存器的 C 引脚会让默认模式和 Quartus 模式分别求得 8 ns 和 12 ns 的首个上升沿。改用带明确波形的物理主时钟端口后，两种模式都求得 8 ns。 [AMD 生成时钟源定义](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/create_generated_clock)

生成器使用时钟模型追踪到的主时钟相对捕获沿。在反相情形下，`-source` 指向主时钟声明绑定的唯一端口或引脚，输出目标也要唯一匹配一个寄存器位。可定位的源包括顶层端口、层级端口及寄存器 Q 引脚。共享同一源的多时钟、无法唯一定位的源和未知上电状态继续保留复核注释。Strict CDC 沿用策略 55。

## macOS 验证

- Icarus Verilog 13.0 独立仿真。反相信号稳定后、主时钟第一个上升沿前设置初值。反相引脚的上升沿触发分频测得 8、18 ns，下降沿触发分频测得 12、22 ns。
- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，921 项 CTest 全部通过。默认和 Quartus 模式均验证了顶层主时钟和生成层级中的上游寄存器 Q 引脚。共享源反例走人工复核。另对层级总线端口 `u/clk[3]` 做了两种模式的回读，波形均为 8、18 ns。
- 比较 SystemVerilog 与 VHDL 工程语料的 109 个固定配置。CDC、诊断、严格验收和建议 SDC 均与基线一致。反相分频的源选择由专项复现验证。
- arm64 DMG 与 tar.gz 通过 SHA-256 校验，DMG 的 ad hoc 签名和 Cocoa 应用通过验证。两个包内 CLI 均生成相同的建议 SDC，两种模式回读的波形与独立仿真一致。Gowin Cam2DVI 默认 60 Hz 整板报告与基线一致，共解析 20 个时钟和 7,006 个寄存器。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/inverted-divider-suggestions-packages"
```
