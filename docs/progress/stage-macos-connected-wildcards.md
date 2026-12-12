# 解析跨实例的 SystemVerilog 通配模式

基线为本地提交 `264d695`，OpenCDC 0.96.1、Strict CDC 策略 80。右侧的 X/Z 能在生成中间表示时消去。模式值来自模块端口时，原先的分析仍保留对应的左侧依赖。用子模块输出 Z 复现后，旧版把被遮掉的无驱动输入计入诊断，将只由一个同步位放行的数据归为独立跨域，也保留了固定不匹配后的失活路径。

策略 81 为仍有动态模式位的 SystemVerilog `==?`、`!=?` 和整型 `inside` 保留右侧通配语义。解析实例端口和别名后，常量分析仅在右侧已证明为 X/Z 时忽略对应位置。右侧仍未解析的位保留依赖。匹配成立时，右侧已知的二进制位可以约束左侧。非匹配条件只有在其他有效位均已匹配且只有一位可能不同的情况下，才确定该位的反向电平。受比较控制的时钟选择也使用这些常量证明。

## macOS 验证

- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建和 921 项 CTest 全部通过。
- 八个数据用例覆盖跨实例的等于、不等于和 `inside`，以及全通配、固定不匹配、动态模式和参与比较的未驱动位。负例确认动态位仍可能独立放行跨域数据，左侧未驱动位在与固定 0 比较时仍会报告。
- 时钟用例中，固定不匹配的输出归为停钟。全通配的选择器保留主时钟 `P` 及其捕获域。左侧实际参加比较的 X 继续使时钟未解析。
- 对比 109 个固定语料配置，Strict CDC 判定、时钟分析、跨域报告和建议 SDC 一致，`CDC-UNDRIVEN` 总数均为 2,856。
- 以三级同步深度对比 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3，分别得到 243、138、7 和 209 条路径，指纹、同步器分类及 Strict CDC 判定一致。
- `qualifier-connected-packages` 下的 DMG 和 tar.gz 均通过 SHA-256 校验。只读挂载 DMG 后验证了应用的临时签名，并用包内 CLI 和 Cocoa GUI 跑通八个数据用例。包内 CLI 确认三个时钟结果。两个安装包内的 CLI 均与原生构建的 CLI 字节一致。用 tar.gz 内的 CLI 验证 Cam2DVI 60 Hz 板卡示例，得出 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径，路径描述与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/qualifier-connected-packages"
```
