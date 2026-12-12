# 生成时钟的边沿建议

基线为本地提交 `840e189`，OpenCDC 0.96.1、Strict CDC 策略 55。复现工程含两个下降沿翻转寄存器和一个下降沿计数器。旧版仅为这些寄存器输出复核注释。

分频寄存器使用单一且同极性的主时钟，且主时钟波形和上电状态均已知时，建议 SDC 从首个输出上升沿计算后续下降沿和下一上升沿。下降沿翻转、加一与减一计数器及具有不同起始状态的上升沿翻转可导出 `-edges`。用低位状态计算计数器首次进入高半区所需的采样次数。对反相时钟引脚、上电状态未知的下降沿分频和只有模型频率比例的下降沿分频保留复核注释。分析与 Strict CDC 判定沿用策略 55。 [AMD Vivado 边沿定义示例](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Example-Two-Division-by-2-With-the-edges-Option)

## macOS 验证

- Icarus Verilog 13.0 以周期 10 ns、首个上升沿 2 ns、首个下降沿 8 ns 驱动复现工程。初始为 0 的下降沿翻转测得 8、18、28 ns，初始为 1 的翻转测得 18、28、38 ns，计数器最高位测得 78、158、238 ns。
- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，920 项 CTest 全部通过。默认约束模式与 Quartus 模式的回读结果均与仿真吻合，并检查了降计数器、初始为 1 的上升沿翻转以及两个待复核反例。
- 对比 SystemVerilog 与 VHDL 工程语料的 109 个固定配置。CDC、诊断、验收判定及建议 SDC 均与基线一致，新边沿由专项复现验证。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验，DMG 的 ad hoc 签名和 Cocoa 应用通过验证。两个包内 CLI 生成相同的建议 SDC，打包 CLI 回读得到 20、20、160 ns 及对应波形。Gowin Cam2DVI 默认 60 Hz 整板报告与基线一致，共解析 20 个时钟和 7,006 个寄存器。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/divider-waveform-suggestions-packages"
```
