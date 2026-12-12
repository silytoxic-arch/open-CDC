# 按位证明数据写入下的固定寄存器输出

基线为本地提交 `7669ec2`，OpenCDC 0.96.1、Strict CDC 策略 92。数据输入即使一直等于二进制上电值，基线也可能将寄存器作为动态 CDC 源或时钟门控输入。

策略 93 验证寄存器段的每一位。当普通时钟写入只加载上电值或写回同一位，且所有可达复位也保持该值时，分析按固定输出处理。组合常量可以通过层级、支持的逻辑和已证明固定的前级寄存器传播。带不同启动值的互相反馈、缺少上电值、动态数据和能改变输出的复位保留依赖。XCI 模型中用于表示硬件活动的占位寄存器有明确标记，VIO 的 JTAG 变化、ILA 触发和其他接口模型的动态域继续受检查。

时钟追踪一次最多额外访问 64 个未缓存节点，批量 CDC 寄存器证明每次最多访问 8 个。分析先检查能改变输出的异步复位，随后检查普通时钟写入。CDC 图在收集寄存器证明后复用固定值，组合逻辑查询到未证明固定的寄存器时，在该处停止并保留依赖。展开为寄存器的 RAM 保留直接常量和自身写入、明确停止的时钟或使能，以及已激活复位所支持的证明。动态更新的 RAM 保留依赖，避免按位尝试展开数百万次动态地址更新。

## macOS 验证

- Verilog 定向用例由 14 条 CDC 路径降至 9 条。三位总线的归约路径由 3 位收窄到会变化的中间 1 位。组合时钟恢复到 B，只由固定寄存器驱动的时钟按停止处理。互换不同上电值的反馈保留两条跨域。
- VHDL 定向用例由 3 条路径降至 2 条。跨层级常量仅消除上电值匹配的输出路径，首次写入会改变值的输出仍参与跨域分析。
- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，启用警告即错误的 Release 构建通过。最终 924 项 CTest 全部通过，包含 VIO 跨域回归。
- 对比固定 SystemVerilog 与 VHDL 语料的 109 个工程配置，严格验收判定一致，未驱动依赖诊断共 2,856 条。对比时归一化生成 XCI 文件的临时名称。MIPI CSI-2 RX 的四条 ILA 路径仅更新了合成模型中的源码列号，指纹和分类一致。两版均报告异步非常量加载和未支持的 `set_false_path -through`，已校正语料脚本原有的警告数量预期。
- FMCOMMS2 的四条 DAC 控制握手路径由 240 位收窄为 231 位。关闭交叉开关后，每条总线最低 9 位的掩码使能和通道选择都保持为 0。四条路径的指纹、握手分类与验收一致。语料使用 Analog Devices HDL 提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f`，在 `up_dac_channel.v` 和 `up_xfer_cntrl.v` 中核对数据写入、初值及复位值。
- Corundum ZCU106 的四条 PFC 路径被排除。两个接口各有一个发送请求寄存器和一个接收确认寄存器，它们的上电值和所有写入值均为 0。路径总数由 219 降至 215，仍有 10 条未同步路径。语料使用 Corundum 提交 `1ca0151b97af85aa5dd306d74b6bcec65904d2ce`，在 `mqnic_port.v` 中核对初值和每处赋值。
- 以三级同步深度对比 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3，路径数分别为 243、138、7 和 209。路径指纹、同步器分类及严格验收一致。
- Corundum ZCU106 的 CDC 阶段在相同对比批次中由 5.597 秒降至 5.004 秒，定向单次试跑为 6.244 秒。Taxi ADM PCIe 的 CDC 阶段由 14.840 秒增至 15.190 秒，603 条路径全部保留。
- SURF PGP3 的 CDC 阶段由 0.474 秒增至 0.513 秒，保留全部 209 条路径。262,144 位动态数据输入的单次耗时由 0.09 秒增至 0.13 秒，峰值 RSS 由约 95 MB 增至 113 MB，两次均报告 1 条跨域路径。
- `register-data-invariant-packages` 下的 DMG 和 tar.gz 均通过 SHA-256 校验，包内 CLI 与原生 arm64 构建字节一致。只读挂载核验应用临时签名。两个 HDL 定向用例的包内 CLI、HTML 和 Cocoa GUI 验证通过。Cam2DVI 60 Hz 板卡例得到 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径，路径描述一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/register-data-invariant-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/register-data-invariant-packages"
```
