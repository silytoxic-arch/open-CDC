# 建议 SDC 的分频依据

基线为本地提交 `42de7d6`，OpenCDC 0.96.1、Strict CDC 策略 55。旧版给普通采样寄存器和带使能的翻转寄存器生成二分频约束。向量 `[7:4]` 的独立翻转位和二进制计数器第 7 位均被建议为 256 分频。模型明确给出三分频时，旧建议仍导出二分频。

建议生成器现检查寄存器时钟边沿和更新逻辑。直接翻转产生二分频。无条件加一或减一的计数器按归一化位位置推导，且核对影响该位的低位状态是否由同一个运算更新。已有模型给出的整数比例可在主时钟周期尚未知时使用。无法验证的分频和波形仅输出待复核注释，涉及这些时钟族的异步组建议留给人工处理。Strict CDC 判定沿用策略 55。

## macOS 验证

- Icarus Verilog 13.0 用 10 ns 输入独立仿真。向量第 7 位的逐位翻转周期为 20 ns，计数器第 7 位为 160 ns，关闭使能的翻转寄存器没有上升沿。
- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，919 项 CTest 全部通过。建议 SDC 回读后得到 20、160、160 和 30 ns，分别来自翻转位、增计数器、降计数器与现有模型。普通采样、条件翻转与下降沿寄存器保留复核注释。其他时钟族照常生成建议。
- 比较 SystemVerilog 与 VHDL 工程语料的 109 个固定配置，时钟模型、CDC、诊断和验收结果一致。7 个配置的建议 SDC 有变化，生成时钟建议共从 14 条降为 1 条，时钟组建议从 7 条降为 4 条。ULX3S ZX Spectrum 的三位计数器输出仍建议八分频。Tang Nano NES 的控制脉冲和音频输出等八项改为人工复核。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验，DMG 的 ad hoc 签名和 Cocoa 应用通过验证。两个包内 CLI 生成相同的建议 SDC 和分析报告。Gowin Cam2DVI 默认 60 Hz 整板报告与基线一致，共解析 20 个时钟和 7,006 个寄存器。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/verified-divider-suggestions-packages"
```
