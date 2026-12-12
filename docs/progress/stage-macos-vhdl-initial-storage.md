# macOS VHDL 静态信号初值

本阶段以 `0dc71ea` 为基线，将 Strict CDC 从策略 182 更新到 183。VHDL 显式初始化的信号位，只在值可确定为 0 或 1 且该位没有运行时驱动时，才生成常量驱动。记录字段及向量切片按实际位宽核对。时钟过程、锁存器、连续赋值、输入、双向口及子实例输出均保留原来的驱动。含无法验证的过程或端口写入的模块保留原有诊断。 [IEEE Std 1076-2019 §14.7.3.2](https://www.0x04.net/~mwk/vstd/ieee-1076-2019.pdf#page=249)

## 复现和回归

最小用例含默认关闭的旁路、带初值的记录字段和部分写入的向量。旧版在关闭旁路时报告 3 条未驱动依赖，启用旁路后报告 2 条。候选两种配置均清除误报。验收用例另在开启旁路时从另一时钟域写入状态寄存器，原始发射和捕获端点仍报告跨域。测试同时覆盖低位连续赋值、低位子实例输出、未初始化或非二值位及被跳过的定时写入过程。后两类仍可触发 Strict CDC 阻断。

实际工程使用 SURF 固定提交 `f0b5e3a7b5ab191be1cb5f4453e418299181c9d8`，保持语料中的原始 HDL、IP 配置和两种参考时钟设置。XAUI 的 GTHE4 和 GTYE4 包装各去掉一条 `bypDrop` 误报，禁用旁路 FIFO 时信号保持声明的 0。CAUI-4 的 161.1328125 MHz 和 156.25 MHz 配置各去掉六条 `rxAxis` 误报，CMAC 写入的字段和切片仍由子实例驱动。四个配置共有 64 条跨域路径，路径记录与时钟分析逐项一致。 [SURF 许可](https://github.com/slaclab/surf/blob/f0b5e3a7b5ab191be1cb5f4453e418299181c9d8/LICENSE.txt) · [XAUI 旁路](https://github.com/slaclab/surf/blob/f0b5e3a7b5ab191be1cb5f4453e418299181c9d8/ethernet/EthMacCore/rtl/EthMacRxFifo.vhd#L121-L152) · [CAUI-4 声明与连接](https://github.com/slaclab/surf/blob/f0b5e3a7b5ab191be1cb5f4453e418299181c9d8/ethernet/Caui4Core/gtyUltraScale%2B/rtl/Caui4GtyIpWrapper.vhd#L934-L938)

ArtyS7 RPU SoC 使用原始 XPR，器件 `xc7s50csga324-2`，顶层 `rpu_top`，固定提交 `a2826f5ea72b12eac3c32a40d2ba641ca9e0e32b`。八处视频缓存、DDR 接口和 UART 的显式初值进入常量依赖分析，10 条跨域路径逐项一致。f32c 的 ULX3S SDRAM 视频配置去掉六条未驱动误报，其中包括静态波特率表与未写入的向量位。15 条跨域路径逐项一致。 [RPU 原始声明](https://github.com/Domipheus/ArtyS7-RPU-SoC/blob/a2826f5ea72b12eac3c32a40d2ba641ca9e0e32b/hdl/rpu_top.vhd#L454-L498) · [f32c 波特率表](https://github.com/f32c/f32c/blob/546d817ee66a58dd282c44c8cc845b608b9b111c/rtl/soc/sio.vhd#L103)

109 个固定工程配置的报告对照中，20 个配置共减少 63 条 `CDC-UNDRIVEN`，总数由 1,425 降至 1,362 条。无新增诊断，全部时钟分析、CDC 明细、建议 SDC 和 Strict CDC 结论逐项一致。Nexys A7 演示的五组视频叠加只读表和一组温度传感器初始化表也从未驱动诊断中消除。

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。OpenCDC 版本为 0.96.1，Release 构建启用警告即错误。完整 CTest 通过 996 项，含新的 VHDL 验收用例、Qt 与安装冒烟。

两套语料脚本均返回 0，覆盖 62 个 SystemVerilog 或混合项目、47 个 VHDL 项目以及各自的 Gowin 和 XCI 专项检查。

本地 DMG 和 TAR.GZ 均通过 SHA-256、arm64 架构、应用签名及系统 Tcl 链接检查。两个包内的 Cocoa 应用都通过固定初值的正例并阻断未初始化位的反例，消息搜索、最大延时和取消也通过。完整 CLI 验收分别从已挂载镜像和解出的归档二进制执行。应用使用本机 ad-hoc 签名。

```sh
build_dir=../macos-local/build
corpus_root=../..
LC_ALL=en_US.UTF-8 cmake --build "$build_dir" --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir "$build_dir" -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
