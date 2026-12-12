# 将高优先级异步保持应用到低优先级复位

基线为本地提交 `ba5e23b`，OpenCDC 0.96.1、Strict CDC 策略 89。Verilog 和 VHDL 的高优先级异步分支未写某段寄存器位时，基线会限定普通时钟写入，却仍把排在其后的复位分支作为独立路径。明确被遮蔽的复位因此仍会进入跨域组，悬空复位还会触发未驱动诊断。

策略 90 对实际写入段建立带有前置保持条件的复位谓词。CDC 追踪可达的低优先级复位和动态保持条件，持续保持时排除不可达依赖。已知二进制上电值且所有写入均被阻止时，按固定输出处理。用于 SDC/XDC 匹配的原始复位引脚保留，同步器检查比较有效谓词。Verilog 的精确条件保留 X/Z 匹配行为。

## macOS 验证

- Verilog 定向用例移除两个被遮蔽的复位组成员，补报动态保持进入可达复位的路径。恒定保持的初始化位作为固定输出使用，组合时钟恢复到主时钟 B。悬空低优先级复位的 `CDC-UNDRIVEN` 消失。
- VHDL 定向用例排除同类不可达复位，补报动态资格条件。使用原 `PRE` 引脚的时序例外只匹配复位路径。
- 同一个两位寄存器中，高位仍可在首次事件改变，低位因高优先级保持而固定。仅高位保留复位组成员和下游跨域路径。
- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，924 项 CTest 全部通过。
- 对比最终二进制的 109 个固定工程配置，严格验收、时钟、跨域路径、诊断和建议 SDC 均一致，`CDC-UNDRIVEN` 共 2,856 条。
- 以三级同步深度对比 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3，路径数分别为 243、138、7 和 209。路径指纹、同步器分类和验收结论一致。
- `async-hold-priority-packages` 下的 DMG 和 tar.gz 均通过 SHA-256 校验，包内 CLI 与原生构建字节一致。只读挂载核验应用临时签名，包内 CLI、HTML 和 Cocoa GUI 通过两个定向用例。包内 CLI 分析 Cam2DVI 60 Hz 工程，得到 20 个时钟、7,006 个已解析寄存器和 243 条路径，路径描述一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/async-hold-priority-packages"
```
