# 归约时钟转发与极性

基线为本地提交 `b60ba94`，OpenCDC 0.96.1、Strict CDC 策略 40。归约时钟用例中，基线有 9 个寄存器时钟未解析，把门控输出归到了使能端口，并报告生成时钟来源和输出延迟参考引脚两条未匹配约束。

策略 41 将只剩一个有效输入的向量逻辑与归约作为时钟转发处理。归约 AND/OR 接受已证明的中性电平和来自同一驱动的重复位。归约 XOR 用固定一位的奇偶决定极性，重复动态位保留四态的不确定性。该判定同时用于门控时钟评分、寄存器建域、生成时钟来源和参考引脚。

正例的 11 个寄存器全部建域并通过 Strict CDC。AND/OR 与门控输出保持主时钟的上升沿，逻辑非和奇校验输出取主时钟的下降沿。Quartus 生成时钟 `G` 从 `A` 继承正确极性，周期为 20 ns，波形为 `{8 18}` ns。未连接负载的反相参考输出也能解析。反例中存在两个独立输入、显式 X/Z 或重复 XOR 动态位的 5 条时钟仍触发未解析阻断。Icarus Verilog 13.0 再现了 2 ns 的上升沿捕获、8 ns 的反相捕获和 12 ns 的门控上升沿。

若追踪到厂商模型的占位输出，时钟保持未解析。AMD `IBUFDS_GTE3/4.ODIV2` 在 `REFCLK_HROW_CK_SEL=2'b10` 时驱动硬件低电平，因此该模式保留固定时钟，保留值 `2'b11` 则保持未解析。 [AMD UG576](https://docs.amd.com/api/khub/documents/X8hVhAx~JVBkxiZRAjsdRg/content#page=28) · [AMD UG578](https://docs.amd.com/api/khub/documents/BY7rRWkUQliMvNvosLhSZA/content#page=20)

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，902/902 项 CTest 通过。
- 对比 109 个固定上游版本的真实工程配置。严格验收结果和跨域路径均保持一致，`CDC-UNDRIVEN` 总数均为 2,857。唯一报告变化在 MiSTVGA，388 个未解析时钟的诊断现在指向具体的未验证 PLL 模型输出。MiSTVGA 的语料断言仍然匹配。
- 102,378 寄存器基准的 17,788 条跨域路径和规则计数一致。两版交替执行各五次，耗时中位数为 0.871 秒与 0.887 秒。
- arm64 DMG 和 tar.gz 的 SHA-256 校验通过。DMG 内本地临时签名已验证，包内 CLI 和原生 Cocoa GUI 均通过归约时钟正例，CLI 继续阻断反例。Cam2DVI 默认 60 Hz 的 20 个时钟、7,006 个已解析寄存器及整板分析结果与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/reduction-clock-packages"
```
