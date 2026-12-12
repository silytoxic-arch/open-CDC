# Tcl 选择器中的待解析周期

基线为本地提交 `8d5d64f`，OpenCDC 0.96.1、Strict CDC 策略 47。待解析周期插入时钟名后产生 `B_nan`。最小用例中存在同名时钟，直接指定时钟组和通过 `get_clocks` 指定时钟组都会错误地标记互斥并省略跨域路径。假路径用例则把关系未知的双级同步链标成异步。三种基线用例都通过了严格验收。

策略 48 在解析约束操作数时检查待解析周期。时钟和端点查询保留待解析状态，外层命令跳过采用该结果的约束。`CON-TCL-DEFERRED-OPERAND` 在使用 `-quiet` 时仍为警告。范围选择和约束文件路径也检查待解析值。纯数值延时仍可携带待解析周期并保留已经确定的端点信息。

四个回归分别覆盖直接时钟组、经查询的时钟组、时钟级假路径及寄存器级假路径。每个回归均保留一条关系未知的跨域路径，并阻断严格验收。字面指定 `B_nan` 的两种约束均按预期生效。单元测试还覆盖 `set_input_delay`、文件选择和已知数值延时端点。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，913/913 项 CTest 通过。
- 对比 109 个固定版本的真实工程配置。所比对的分析字段和 Strict CDC 判定均一致，无驱动诊断维持在 2,857 条。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。DMG 的 ad hoc 签名和原生 Cocoa GUI 通过验证。两个包内 CLI 对六个回归配置的报告和退出码一致。Cam2DVI 默认 60 Hz 整板继续解析 20 个时钟和 7,006 个寄存器，结果与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/tcl-deferred-selector-packages"
```
