# 恒定有效的同步复位

基线为本地提交 `df0690d`，OpenCDC 0.96.1、Strict CDC 策略 36。缩减工程的高有效和低有效同步复位分别固定在有效电平。基线仍追踪被覆盖的写使能和数据分支，总计报告五条无驱动告警。

策略 37 在同步复位已证实恒定有效且时钟仍可采样时，将复位值作为寄存器的有效数据。固定复位控制和被覆盖的普通写入退出依赖检查。保持输出路径的分析，因为复位可能在首次有效时钟沿改变上电值。尚未归为同步复位引脚的普通数据复用仍使用组合依赖规则。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**897/897 项 CTest** 通过，含新增 IR 单元测试及 CLI 和 Qt 验收。
- 固定用例移除五条无驱动告警，保留 `top.launch` 到 `top.loaded` 的信号加载跨域，以及 `top.q_high` 到 `top.sink` 的下游跨域，两条路径逐项与基线一致。`q_high` 上电为 1，首次采样同步清零后变为 0。有效分支恢复可变时，五条无驱动告警均保留。两个用例仍因两条违规跨域路径而退出 3。
- IR 级测试在写使能固定为零时，将信号作为同步复位值，确认数据依赖取自该输入。
- 对比 109 个 SystemVerilog 和 VHDL 工程配置。除策略版本号外，时钟分析、路径、诊断和验收结论均与基线一致，`CDC-UNDRIVEN` 诊断总数均为 2,858。
- arm64 DMG 和 tar.gz 已生成并通过 SHA-256 校验。DMG 完整性和 Cocoa 应用的本地临时签名已验证，打包后的 CLI 与原生 GUI 对两类复位给出一致的验收结论。Cam2DVI 默认 60 Hz 整板报告与本地基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/asserted-reset-packages"
```
