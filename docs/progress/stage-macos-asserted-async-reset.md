# 排除被恒定激活异步复位覆盖的时钟写入

基线为本地提交 `d02e890`，OpenCDC 0.96.1、Strict CDC 策略 85。子模块输出常量 1 或输出 X 供精确不等比较时，可以证明异步复位持续激活。基线仍追踪这些寄存器的普通数据输入，并报告被复位覆盖的未驱动信号。

策略 86 按优先顺序检查异步控制。遇到已知激活的复位，且可能先于它生效的分支及其自身只加载常量或保持寄存器原值时，排除普通数据、时钟使能和同步复位的依赖。前面的已知无效分支不参与判断。潜在的异步事件和寄存器可能发生的首次输出变化继续参与分析。存在可能生效的非恒定异步加载时，保留原先的依赖和覆盖诊断。

## macOS 验证

- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，924 项 CTest 全部通过。
- 定向用例的跨域路径从 8 条降为 4 条，排除被覆盖的普通数据、使能和同步复位。精确不等遇到经实例连线传入的 X 时，移除被复位覆盖的未驱动输入诊断。仍保留动态异步复位、未证实激活的普通比较、被复位寄存器到下游的路径，以及非恒定异步加载诊断。
- 对比 109 个固定语料配置，严格验收、时钟、跨域路径、诊断和建议 SDC 均一致，`CDC-UNDRIVEN` 共 2,856 条。
- 以三级同步深度对比 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3，路径数分别为 243、138、7 和 209，路径指纹、同步器分类和验收结论均一致。
- `asserted-async-packages` 下的 DMG 和 tar.gz 均通过 SHA-256 校验。只读挂载后验证应用的临时签名，包内 CLI 与 Cocoa GUI 通过两个定向用例。两个安装包内的 CLI 与原生构建字节一致。包内 CLI 分析 Cam2DVI 60 Hz 板卡示例，得到 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径，路径描述一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/asserted-async-packages"
```
