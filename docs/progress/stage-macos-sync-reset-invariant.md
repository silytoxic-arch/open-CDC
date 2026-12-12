# 按位证明恒定同步复位下的固定输出

基线为本地提交 `3b90106`，OpenCDC 0.96.1、Strict CDC 策略 91。基线已能在恒定同步复位生效时跳过普通数据写入，但上电值与同步复位值相同的寄存器仍可能作为动态 CDC 源或门控时钟输入。

策略 92 按位检查二进制上电值。恒定激活的同步复位必须保留该值，所有可达异步加载也必须保留该值，才能将其从动态依赖中排除。时钟停止时，同步复位不会触发。已关闭的写使能只阻止普通数据，仍需检查同步与异步复位的值。对仍可变化的位保留普通时钟或异步事件导致的首次变化。物理异步引脚与无捕获时钟的覆盖仍在报告中。

## macOS 验证

- Verilog 定向用例由 10 条 CDC 路径降至 6 条，三位寄存器的归约路径由 3 位收窄到中间 1 位。组合时钟恢复到主时钟 B，两个只由固定寄存器驱动的时钟按停止处理。上电值未知或不同、异步分支能改变值、同步复位为动态的反例均保留。
- VHDL 用例由 3 条 CDC 路径降至 2 条，保留第一次有效时钟沿可能改变的位，组合时钟同样恢复到 B。
- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，924 项 CTest 全部通过。
- 与策略 91 对照 109 个固定工程配置。严格验收、时钟、跨域路径、诊断和建议 SDC 均一致，`CDC-UNDRIVEN` 均为 2,856 条。
- 以三级同步深度对比 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3，路径数分别为 243、138、7 和 209。路径指纹、同步器分类和严格验收一致。
- `sync-reset-invariant-packages` 下的 DMG 和 tar.gz 均通过 SHA-256 校验，包内 CLI 与原生 arm64 构建字节一致。只读挂载核验应用临时签名，包内 CLI、HTML 和 Cocoa GUI 通过两个 HDL 定向用例。Cam2DVI 60 Hz 板卡例得到 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径，路径描述一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/sync-reset-invariant-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/sync-reset-invariant-packages"
```
