# 归约时钟门控

基线为本地提交 `d04910b`，OpenCDC 0.96.1、Strict CDC 策略 41。包含八个寄存器的回归工程中，基线有七个时钟未解析，并把嵌套门控时钟归到控制输入 `hold`。

策略 42 对归约 AND/OR、向量逻辑 AND/OR 和向量逻辑非保留唯一具备时钟证据的来源。其余有效输入是门控控制，继续进入无驱动与组合环路检查。逻辑 AND 由两个向量真值条件构成时，吸收律可消除被包含条件中的冗余信号。多个具有时钟证据的来源、有效 X/Z 常量和动态 XOR 保持未解析，嵌套门控不会改用使能作为时钟。

时钟证据沿用现有评分，来源包括约束声明、直接使用的时钟、已识别的分频器以及名称具有时钟特征的输入。门控标记表示输出依赖时钟与控制，控制翻转可能产生额外边沿。

正例的八个寄存器均使用主时钟 `A`，其中六个被标记为门控。NOR 分支在主时钟下降沿采样。两个吸收律变体直接转发时钟并忽略被遮蔽的无驱动控制。仍有效的无驱动控制 `missing` 会阻断验收。歧义反例中的六个寄存器保留未解析状态。

Icarus Verilog 13.0 仿真验证了 AND 门控、NOR 捕获沿和冗余控制被遮蔽的行为，也复现了 OR 控制翻转在主时钟静止时产生捕获沿。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，903/903 项 CTest 通过。
- 对比 109 个固定版本的真实工程配置。忽略策略版本号后，分析字段和 Strict CDC 判定均一致，`CDC-UNDRIVEN` 诊断总数均为 2,857。
- 102,378 寄存器基准的 17,788 条跨域路径和规则计数一致。两版交替执行各五次，耗时中位数分别为 0.822 秒与 0.881 秒。
- 1,023,456 寄存器基准的 177,745 条跨域路径和规则计数一致。两版各执行一次，实测耗时为 26.03 秒与 24.31 秒，峰值 RSS 分别为 2,941.5 MB 与 2,919.0 MB。
- arm64 DMG 和 tar.gz 通过 SHA-256 检查。已验证 DMG 的本地临时签名和原生 Cocoa GUI，包内 CLI 对三个门控用例的判定与构建产物一致。Cam2DVI 默认 60 Hz 整板报告继续保留 20 个时钟与 7,006 个已解析寄存器，报告与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/gated-reduction-packages"
```
