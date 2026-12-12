# 异步控制触发的分频边沿

基线为本地提交 `efa633e`，OpenCDC 0.96.1、Strict CDC 策略 55。最小工程中的分频寄存器能被独立置位，并用其输出捕获主时钟域的数据。旧版将两个域判为同步，报告零条跨域路径，推断分频和显式生成时钟两种配置均通过严格验收。Icarus Verilog 13.0 确认置位在 2 ns 产生分频上升沿，当时主时钟仍为低电平，第一主时钟边沿在 5 ns。

策略 56 检查直接或通过固定传递逻辑驱动时钟的寄存器。异步控制可改变被选时钟位时，保留其域及主时钟标识，时序关系按未知处理。明确失活的控制和保持本位原值的异步分支不影响判断。已有周期比例按名义值显示，Tcl 条件、周期筛选和同周期虚拟时钟推定均使用可验证的周期。标准原语由其已有的厂商模型处理。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，921 项 CTest 全部通过。推断分频、显式生成时钟、依赖周期的 Tcl 条件和过滤集合均保留跨域路径。名义周期等于虚拟时钟周期时仍保留输出跨域。固定失活的异步控制和同步复位均通过验收。另验证了异步分支只改写同一寄存器的另一位时，被用作时钟的保值位保持原有时序关系。
- 比较 SystemVerilog 与 VHDL 工程语料的 109 个固定配置，严格验收的通过或阻断判定均一致。TangMega Audio Music 的两级计数器具有异步清零，新增 3 条路径。CSI2Rx IceBreaker 的字时钟计数器可异步清零，新增 2 条路径。Basys3 XADC 的显示分频增加时钟诊断，路径数一致。三者的建议 SDC 更新待复核说明，未增减约束命令。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验，DMG 的 ad hoc 签名和 Cocoa 应用通过验证。两个包内 CLI 对六个案例生成相同报告。Gowin Cam2DVI 默认 60 Hz 整板仍解析 20 个时钟及 7,006 个寄存器。源 RTL 的异步复位可拉低 `de_o`，该输出连接 `cmos_16bit_clk` 并通过约束命名为 `cmos_pclk_div2`。报告保留原有 226 条路径，并新增从摄像头像素时钟到该分频域的 17 条未知跨域路径。
```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/divider-async-control-packages"
```
