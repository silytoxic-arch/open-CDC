# 生成时钟源的动态极性

基线为本地提交 `42d30f4`，OpenCDC 0.96.1、Strict CDC 策略 44。最小用例用条件表达式在主时钟 `A` 的两个极性间切换，生成时钟 `G` 从该引脚取得源。默认约束模式推断了固定波形并通过严格验收。Quartus 模式报告源极性歧义，两种模式都依然判定 `A` 和 `G` 同步，省略了发往 `G` 的跨域路径。Icarus Verilog 13.0 验证了主时钟保持低电平时，仅翻转选择信号就能触发 `G` 采样。

策略 45 在默认和 Quartus 约束模式保留 `G` 的主时钟标识，同时标记同步关系未知。比例约束可用于显示有明确标注的名义周期。由同一源间接派生的时钟继续继承波形歧义，基于边沿的约束保留未知周期。Tcl 在读取约束时需要已证明的源波形来计算此类边沿定义的周期。

最小用例在两种约束模式中均保留一条关系未知的跨域路径。三层回归保留三条路径，并检查显式异步组和主动使用 `-include_generated_clocks` 的约束。自动继承时钟组关系只沿可验证的主时钟链接。稳定反相源继续遵循各约束模式的波形规则。

Tcl 源引脚查询和 I/O 延时参考引脚共享固定标量门及固定多路选择器的转发判定。跨模块 `enable=1` 保持时钟的周期查询有效。固定多路选择器选中反相路径时，无寄存器时钟负载的输出参考引脚也保留主时钟极性。回归检查默认参考沿及 `-clock_fall` 的对应边沿。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，906/906 项 CTest 通过。
- 对比 109 个固定版本的真实工程配置。分析结果和 Strict CDC 判定一致，无驱动诊断均为 2,857 条。策略变化由针对性回归和 RTL 仿真验证。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验，DMG 的 ad hoc 签名和原生 Cocoa GUI 通过验证。两个包内的 CLI 对五个回归配置生成一致的报告及退出码。Cam2DVI 默认 60 Hz 整板保留 20 个时钟和 7,006 个已解析寄存器，分析结果与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/generated-source-polarity-packages"
```
