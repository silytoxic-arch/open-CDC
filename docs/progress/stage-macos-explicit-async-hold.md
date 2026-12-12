# 按位识别异步分支中的显式保持

基线为本地提交 `7bb6751`，OpenCDC 0.96.1、Strict CDC 策略 90。Verilog 和 VHDL 的异步分支如果写回寄存器当前值，基线仍将这些位归为异步加载。一个分支同时加载常量与写回原位时，整个寄存器段触发非恒定异步加载诊断，并继续追踪已被恒定分支阻止的数据写入。

策略 91 比较每个分支的实际目标位和赋值来源。来源是同一个寄存器的同一位时，按照显式保持拆分寄存器段，并沿用普通写入和低优先级复位的资格限制。跨位加载继续接受非恒定异步加载诊断。寄存器位拥有二进制上电值，且时钟写入和所有复位写入均无法发生时，时钟和 CDC 共用固定输出证明。

## macOS 验证

- Verilog 和 VHDL 定向用例的 CDC 路径均从 4 条减为 3 条。两条非恒定异步加载误报消失。混合赋值只保留高位的复位与下游跨域，完全保持的寄存器仍让组合时钟解析到主时钟 B。将高位改为加载低位后，相应的非恒定异步加载诊断保留。
- 禁用普通写入使能时，动态同步复位仍可改变输出。定向用例保留同步复位路径及其下游跨域。
- 新增的固定性探测曾将经过寄存器写使能的反馈传播为组合环路。修正后，缩减的 `casez` 用例保留三条原跨域路径且无组合环路。NESTang 固定工程仍有 49 条路径和 21 条警告，组合环路为零。
- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，924 项 CTest 全部通过。
- 与策略 90 对照 109 个固定工程配置。时钟、跨域路径、诊断、建议 SDC 及严格验收一致，`CDC-UNDRIVEN` 均为 2,856 条。
- 以三级同步深度对比 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3，路径数分别为 243、138、7 和 209。路径指纹、同步器分类和严格验收一致。
- `explicit-async-hold-packages` 下的 DMG 和 tar.gz 均通过 SHA-256 校验，包内 CLI 与原生 arm64 构建字节一致。只读挂载核验应用临时签名，包内 CLI、HTML 和 Cocoa GUI 通过两个 HDL 定向用例。包内 CLI 复核 Cam2DVI 60 Hz 工程，得到 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径，路径描述一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/explicit-async-hold-packages"
```
