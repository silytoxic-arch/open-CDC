# 复合时钟包含未解析分支

基线为本地提交 `82867d4`，OpenCDC 0.96.1、Strict CDC 策略 30。缩减工程的一条时钟路径包含可选的 X 常量。将这条路径放在外层复用器的任一数据端，或与正常时钟进行逻辑或组合，都会让基线仅登记正常分支。三个受影响的寄存器均显示已解析，严格验收退出码为 0。

策略 31 保留已知时钟及其捕获沿，同时将存在未解析分支的寄存器纳入 `unresolved-registers`。JSON、HTML、桌面时钟视图和 CDC 路径继续显示已知分支。固定选择只处理可达分支。引用未完整解析的网络时，生成时钟和 I/O 参考引脚报告隐式选择不完整。显式指定已知且可达的时钟仍可使用。自动推断的分频器也不会从部分已知的上游时钟建立主从关系。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**884/884 项 CTest** 通过，含新增的 Qt 严格验收、隐式主时钟和 I/O 参考选择用例。
- 缩减工程严格验收退出码由 0 改为 5，三个寄存器报告未解析分支，四个寄存器均保留已知的 `P` 上升沿。固定选择的寄存器仍为已解析。使用独立的虚拟时钟 `S` 作为输入参考时，四条从 `S` 到 `P` 的 CDC 路径全部保留。
- 对比 109 个 SystemVerilog 和 VHDL 工程配置。除策略版本号外，时钟分析、CDC 路径、诊断和严格验收结果与基线一致，`CDC-UNDRIVEN` 诊断总数均为 2,858。
- arm64 DMG 和 tar.gz 已生成。已通过 DMG 完整性、Cocoa 应用的本地临时签名、两个归档的 SHA-256，以及打包 CLI 和原生 GUI 的验收测试。Cam2DVI 默认 60 Hz 的整板分析仍包含 20 个时钟和 7,006 个已归域寄存器，与本地基线的报告一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/partial-clock-packages"
```
