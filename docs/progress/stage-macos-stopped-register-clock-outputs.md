# 停钟寄存器输出用作时钟

基线为本地提交 `cc8d29d`，OpenCDC 0.96.1、Strict CDC 策略 33。缩减工程将停钟寄存器的输出接到下游时钟。基线推断出五个无依据的额外分频域，将停止的同步数据依赖纳入检查，并把一次常量异或后的捕获沿归到了错误的极性。

策略 34 将停钟、异步控制均已证实无效且具有二值上电值的 RTL 寄存器按位作为固定电平传播。Verilog ANSI 输出变量的声明初值进入统一 IR，支持继续沿这种寄存器反馈到下游时钟。存在可达异步控制或未知上电值时，输出时钟保留未解析诊断。厂商结构模型中的虚拟寄存器沿用其已建模的时钟定义。MiSTVGA 的 Arria V TX 模型用虚拟翻转寄存器标识 `txpmalocalclk` 域，其初始化只服务于模型，不能证明物理输出固定。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**891/891 项 CTest** 通过，含 CLI 和 Qt 的新增严格验收回归。
- 缩减工程只保留真实的 `P` 时钟。三个下游时钟固定，正常路径的捕获沿分别为 `P` 上升沿和下降沿。由异步置位改变的输出和上电电平未知的输出均按未解析记录。异步置位依赖继续出现在报告中，已停钟的同步数据输入不再触发无驱动告警。严格验收仍退出 5。
- 在同一工程为 `static_q[0]` 显式声明时钟 `EXPLICIT`，下游寄存器使用该约束时钟的上升沿。
- 对比 109 个 SystemVerilog 和 VHDL 工程配置。除策略版本号外，MiSTVGA 及其余配置的时钟、路径、诊断和严格验收结果均与基线一致，`CDC-UNDRIVEN` 诊断总数均为 2,858。
- arm64 DMG 和 tar.gz 已生成。DMG 完整性、Cocoa 本地临时签名和两个归档的 SHA-256 均已验证，打包后的 CLI 和原生 GUI 对停钟回归给出一致的严格验收结论。Cam2DVI 默认 60 Hz 整板报告与本地基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/stopped-register-packages"
```
