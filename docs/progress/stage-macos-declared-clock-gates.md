# 显式生成时钟的门控检查

基线为本地提交 `c21d1ec`，OpenCDC 0.96.1、Strict CDC 策略 57。把 `create_generated_clock` 应用于 `clk & en` 的输出时，旧版将门控域与主时钟视为同步。外部使能可以独立触发捕获，报告却显示零条跨域路径，并通过严格验收。使用该名义周期的 Tcl 分支还能把两个域声明为互斥。

策略 58 用隐式门控的同一套使能检查验证显式生成时钟目标。若通过定值传递、反相或单源门控到达未经验证的使能，报告保留生成时钟名称、主时钟和可计算的名义比例，波形留空。下游时钟可保持与该门控域的关系，同时继承其未验证的上游时序。Tcl 在读取时钟属性时按当时的声明验证门控。后续在时钟模型中求值的周期筛选也只采用已验证的周期。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，921 项 CTest 全部通过。外部门控、反相目标、二级派生、依赖周期的 Tcl 条件及周期筛选五种配置从零条跨域且通过验收变为一条未知跨域并阻断。下降沿更新的与门使能保留声明波形及同步关系，Tcl 仍能读取其 10 ns 周期。
- 对比 SystemVerilog 与 VHDL 语料的 109 个固定配置，分析诊断、时钟模型、跨域报告、严格验收判定和建议 SDC 均一致。报告中的严格验收策略编号更新为 58。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。两个包内的 CLI 为六个案例生成相同报告。DMG 的 ad hoc 签名及 Cocoa 应用通过验证。Gowin Cam2DVI 默认 60 Hz 整板保留 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/declared-gate-packages"
```
