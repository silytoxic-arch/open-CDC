# 时钟组之间的冲突

基线为本地提交 `4fbcd92`，OpenCDC 0.96.1、Strict CDC 策略 54。同一对时钟由异步组及互斥组同时覆盖时，旧版选择第一条声明。交换声明顺序使报告在零条和两条跨域路径之间变化，两种顺序均通过严格验收。AMD 文档区分异步与互斥时钟的关系。OpenCDC 使用这些声明决定跨域路径的筛选与分类。 [AMD 异步组说明](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Asynchronous-Clock-Groups) · [AMD 物理互斥组说明](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Physically-Exclusive-Clock-Groups)

策略 55 对两类声明分别解析成员及继承的生成时钟。两类声明同时命中时，时钟对的关系保持未知，报告保留两条声明的位置。每对冲突声明汇总受影响的时钟对数量和最多三个示例。显式冲突优先于同周期的虚拟时钟推定及默认同步设定。SDC 生成器要求人工复核冲突的时钟对。逻辑和物理互斥在 CDC 中仍归为同一种互斥关系。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，918 项 CTest 全部通过。正反两个声明顺序均保留两条未知跨域路径，并给出两个约束位置。虚拟时钟案例即使启用默认同步，也保留一条输入和一条输出跨域路径。生成时钟用例验证冲突的继承、诊断汇总及邻近已知同步关系。
- 对比 SystemVerilog 与 VHDL 工程语料的 109 个固定配置，时钟模型、CDC 报告及验收判定一致。8 个配置中的 35 条 `CON-GROUP-RELATED` 提示调整措辞，描述声明与生成关系。诊断代码、计数和位置一致。
- arm64 DMG 与 tar.gz 均通过 SHA-256 校验，DMG 的 ad hoc 签名和原生 Cocoa 应用通过验证。两个包内 CLI 对四个案例生成相同报告。Gowin Cam2DVI 默认 60 Hz 整板报告与基线一致，共解析 20 个时钟和 7,006 个寄存器。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/clock-group-conflicts-packages"
```
