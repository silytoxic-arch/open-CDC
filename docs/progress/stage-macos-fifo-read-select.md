# 区分异步 FIFO 的读选择和备选数据

基线为本地提交 `da1fe7a`，OpenCDC 0.96.1、Strict CDC 策略 73。一个打包寄存器的高位控制多路选择，低位存放独立的 Gray 计数并作为备选数据。顺序图按寄存器合并依赖后，选择标志覆盖了低位。基线将独立的返回 Gray 路径归给 RAM 的读数据，把该路径报告为异步 FIFO。

策略 74 从读路径实际到达的数据引脚回溯，标记经过多路选择输入或动态索引的依赖。组合节点同时出现在控制和数据分支时，两条路径分别追踪。直接用作数据的宽寄存器只需按连续驱动段判断，无需逐位回溯。超过追踪上限的引脚依赖记为未确定。缺少其他指针证据时保留限定数据分类。读使能和两级本地寄存器依赖仍参与匹配，FIFO 满空比较和深度仍是复核条件。

## macOS 验证

- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，本机 921 项 CTest 全部通过。
- 两个新增用例覆盖 Gray 位仅作备选数据和实际作为多路选择条件。前者报告 `qualified-data`，后者识别 `async-fifo`。两个用例均单独报告返回的 Gray 同步器，Strict CDC 均阻断待验证的协议。用 2,048 深度的 RAM 独立复查，得到同样的分类。
- 对照 109 个固定的 SystemVerilog 和 VHDL 工程配置。扣除策略版本后，CDC 路径、诊断、时钟分析、严格验收判定和建议 SDC 一致。
- 按三级同步要求对照 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3。各路径的同步器类型与策略 73 一致。
- DMG 和 tar.gz 通过 SHA-256 校验。打包 CLI 和采用 ad hoc 签名的 Cocoa 应用验证了六个 FIFO 用例。默认 60 Hz 的 Cam2DVI 整板报告 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径，路径详情与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/fifo-select-packages"
```
