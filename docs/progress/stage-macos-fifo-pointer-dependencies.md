# 按实际读取位匹配异步 FIFO 指针

基线为本地提交 `8297a23`，OpenCDC 0.96.1、Strict CDC 策略 72。时钟域内的状态位和独立的 Gray 计数器位可以打包进同一个寄存器。基线按寄存器匹配时，即使 RAM 只使用状态位控制读取，也会把独立计数器当成返回的读指针。二进制读指针和独立计数器共用寄存器时，派生 Gray 返回也有同样的误判。

策略 73 从跨域数据实际到达的目标位和读使能出发，追踪读选择和地址所依赖的位。帧 FIFO 的写指针候选使用实际目的位或达到项目要求级数的 Gray 同步级位。返回路径按同步首级读取的 Gray 位匹配，允许对应的 Gray 位由读控制使用的二进制位生成。对不连续的读取范围，区间中的位只有在引脚追踪找到实际依赖时才作为证据。控制追踪限于两个本地寄存器层级。FIFO 的满空比较与深度仍是协议复核条件。

## macOS 验证

- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建和本机 921 项 CTest 全部通过。
- 四个定向用例覆盖直接读取 Gray 位及从二进制位派生 Gray 返回。两个无关位复现从 `async-fifo` 改为 `qualified-data`，两个对应位用例仍为 `async-fifo`。四个用例均独立报告 Gray 跨域和协议阻断项。
- 对照 109 个固定的 SystemVerilog 和 VHDL 工程配置。SURF 固定提交 `f0b5e3a7` 的 GigEth GTP7 两条 AXI-Lite FIFO 路径改为关联各自实例中的读指针，50 条跨域和 7 个 FIFO 结构保持一致。两个独立 Gray 结构并入对应的 FIFO，结构总数由 38 降为 36。其余配置的报告除策略版本外一致，109 个配置的严格验收判定、诊断和建议 SDC 一致。
- 按三级同步要求补测 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3。各路径的同步器类型与策略 72 一致。
- DMG 和 tar.gz 均通过 SHA-256 校验。打包后的 CLI 和 ad hoc 签名的 Cocoa 应用均通过四个定向用例。默认 60 Hz 的 Cam2DVI 整板报告 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径，路径详情与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/fifo-pointer-packages"
```
