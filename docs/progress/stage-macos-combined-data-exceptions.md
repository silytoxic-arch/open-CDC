# 多条时序例外共同覆盖聚合数据路径

基线为本地提交 `439c405`，OpenCDC 0.96.1、Strict CDC 策略 95。最小工程将四位寄存器总线送入独立时钟域。四条 `set_false_path` 各自精确覆盖一个实际连接。基线仍报告一条关系未知的四位路径，整条总线由一条等效例外覆盖时才按异步分析。

策略 96 对每个候选发射和捕获时钟对，按各目的数据位实际读到的源位验证 setup 和 hold 覆盖。每次匹配同时检查源位、目的位、时钟边沿和检查类型。组合范围包含间隙时，使用实际组合依赖。分析保留原有路径指纹和规则检查。联合覆盖写入路径备注，按单条例外选择的豁免仍要求该例外覆盖整条路径。

## 本地 macOS 验证

- 四条逐位例外及拆开的 setup、hold 声明均完整覆盖四位路径，CLI 严格验收返回 3 并保留违规。源位和目的位错位，或遗漏一个 hold 检查时，路径仍为关系未知，严格验收返回 5。
- 同一发射引脚有两个候选时钟时，两个发射时钟都命中才记录聚合路径的联合覆盖。XOR 汇合的稀疏源位同样按实际依赖检查，遗漏其中一个输入时保留待审查状态。
- 直接覆盖与联合覆盖用例保留四位路径的指纹。按约束文件匹配的豁免对联合覆盖路径命中数为零。
- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，925 项 CTest 全部通过。
- 固定 SystemVerilog 和 VHDL 语料的 109 个工程配置完成对比。诊断、时钟模型、CDC 结果、严格验收判定和建议 SDC 均与基线一致。
- 4,096 位总线逐位例外的单次本机试跑中，CDC 阶段由 0.003 秒增至 0.044 秒。两版均报告一条聚合路径，策略 96 记录完整覆盖。
- DMG 和 tar.gz 的 CLI 与本机构建字节一致。只读挂载的应用通过 CLI、HTML 和 Cocoa GUI 专项验证。应用使用本地 ad hoc 签名，两个包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/composed-exceptions-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/composed-exceptions-packages"
```
