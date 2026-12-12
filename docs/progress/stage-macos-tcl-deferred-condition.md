# Tcl 条件中的待解析时钟周期

基线为本地提交 `d2ff0cc`，OpenCDC 0.96.1、Strict CDC 策略 45。在最小用例中，`get_property PERIOD` 查询依赖 `get_clocks -of_objects` 的建域结果。读取约束时周期尚不可用，旧的数值比较仍将 `$period <= 10` 视为真。由此执行的 `set_clock_groups -logically_exclusive` 使 A 到 B 的跨域路径消失，严格验收通过。

策略 46 在 Tcl 算术、比较、逻辑和三元表达式中保留周期的待解析状态。依赖该值的 `if`、`elseif`、`for` 和 `while` 条件产生 `CON-TCL-DEFERRED-CONDITION` 警告，并跳过对应分支或尚未进入的循环体。短路逻辑和三元表达式只在能够确定操作数或分支须执行时进行命令替换。直接用于数值延时的待解析周期继续保留约束端点。

最小用例现在报告一条关系未知的 A 到 B 路径并阻断严格验收。使用已声明的命名时钟查询周期时，原有互斥组继续生效并通过验收。回归同时检查变量替换、引号、嵌套 `expr`、循环、短路及生成时钟的边沿周期。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，908/908 项 CTest 通过。
- 比对 109 个固定版本的真实工程配置。分析字段和 Strict CDC 判定与基线一致，无驱动诊断均为 2,857 条。周期条件的变化由专门的正反例验证。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。DMG 的 ad hoc 签名及原生 Cocoa GUI 通过验证。两个包内 CLI 对四个回归配置产生一致的报告及退出码。Cam2DVI 默认 60 Hz 整板仍解析 20 个时钟和 7,006 个寄存器，报告与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/tcl-deferred-condition-packages"
```
