# 外部异步复位的捕获边沿

基线为本地提交 `4458e2e`，OpenCDC 0.96.1、Strict CDC 策略 64。当输入或黑盒输出无时钟归属并驱动异步复位时，旧版只检查接收寄存器的第一个候选捕获边沿。两个时钟域的组合只报告其中一域，同一时钟的可变极性也只报告其中一个边沿。

策略 65 按时钟和边沿分别报告这些复位，并在各组内合并使用同一复位的寄存器。物理输入连接仍按每个源和接收寄存器计一次。限定边沿的时序例外只用于对应的复位组。每组中所有成员都被同一个限定例外覆盖时，报告记录该例外的位置。原有首组的指纹保留，复位同步器的额外捕获边沿有独立指纹。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，921 项 CTest 全部通过。七个定向案例覆盖两个捕获域、单域双极性、限定时钟及边沿、共享的两级复位同步器、单域直接复位，以及已声明同步输入。双边沿案例为每个边沿报告一个两成员组，实际复位连接数为 2。上升沿的例外保留来源，下降沿继续接受 CDC-006 检查。
- Template、NES、SNES、C64 和 Atari800 五个 MiSTer 工程各新增两条复位路径。原始 `sys_top.v` 的 `vgaclk_ddr` 由可选的 VGA 输出时钟驱动，异步清零信号的依赖包括 `SW` 与 `VGA_EN`。新增路径报告第二捕获域并记录原有 SDC 例外。五个工程通过更新后的语料断言，物理复位连接计数一致。
- SystemVerilog 与 VHDL 语料的 109 个固定配置均完成对照，五个 MiSTer 报告合计恢复 10 条复位路径，所有配置的验收判定一致。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。两个包内的 CLI 为七个案例生成相同报告，DMG 的 ad hoc 签名和 Cocoa 应用通过验证。Cam2DVI 整板保留 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/external-reset-packages"
```
