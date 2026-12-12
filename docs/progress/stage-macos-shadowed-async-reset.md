# 排除固定输出寄存器上被遮蔽的异步复位

基线为本地提交 `3cc13cc`，OpenCDC 0.96.1、Strict CDC 策略 87。策略 87 已能按位证明寄存器输出保持上电值，但仍分析排在恒定激活分支之后的低优先级复位。因此，低优先级复位的跨域源仍进入复位组，悬空信号触发未驱动诊断。

策略 88 复用逐位固定性证明。所有输出位固定且存在已证明恒定激活的异步复位时，CDC 图跳过排在该分支之后的复位。有效分支保留原引脚编号，高优先级复位依旧接受跨域检查。缺少二进制上电值、首次事件可能改变输出、总线仍有位可变的寄存器继续检查低优先级复位事件。这些事件可能触发过程执行并加载高优先级分支的值。依赖未验证厂商模型时沿用原分析边界。

## macOS 验证

定向用例中报告的复位跨域连接从 7 条降为 5 条，复位组保持 2 组。低优先级复位组保留缺少上电值、上电值不同及部分位可变的成员。高优先级复位组保留全部成员。精确不等比较在实例连线传入 X 时将该分支判定为激活，跳过之后的悬空复位，消除相应的 `CDC-UNDRIVEN`。

- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，924 项 CTest 全部通过。
- 额外对照一个 VHDL 用例。低优先级复位组由 2 个成员减为 1 个，保留没有上电值的成员。
- 对比 109 个固定工程配置，严格验收、时钟、跨域路径、诊断和建议 SDC 均一致，`CDC-UNDRIVEN` 共 2,856 条。
- 以三级同步深度对比 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3，路径数分别为 243、138、7 和 209。路径指纹、同步器分类和验收结论一致。
- `reset-shadow-packages` 下的 DMG 和 tar.gz 均通过 SHA-256 校验。只读挂载验证应用临时签名，包内 CLI 和 Cocoa GUI 通过定向用例。两个包的 CLI 与原生构建字节一致，均为 arm64。包内 CLI 分析 Cam2DVI 60 Hz 板卡，得到 20 个时钟、7,006 个已解析寄存器和 243 条路径，路径描述一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/reset-shadow-packages"
```
