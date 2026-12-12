# 同步器中间级的提前读出

基线为本地提交 `0d02083`，OpenCDC 0.96.1、Strict CDC 策略 68。复现工程要求三级同步。两路输入经组合逻辑进入第一级，另一个寄存器读取第二级和第三级。分析器已经记录了第二级的额外扇出，但只生成输入组合逻辑的 CDC-004 命中。豁免 CDC-004 后，两个路径都标为安全，Strict CDC 错误通过。

策略 69 将中间级提前读出作为独立的 CDC-002 命中，适用于单比特和多比特路径。只豁免 CDC-004 时，CDC-002 仍阻断验收。第二级满足两级项目要求时，额外读出视为同步器输出。同步器拓扑、路径指纹和豁免文件格式沿用原有定义。

实际 SURF 工程的 `SynchronizerVector.vhd` 从移位链末级驱动 `dataOut`。多个末级位在打包寄存器中不连续，例如四路三级移位链的末级位为 2、5、8、11。消费者索引原先只记录 2 到 11 的区间，导致区间里的首级和中间级被误判为扇出。现在对区间内部候选沿实际引脚依赖核对，仍使用已确认的区间端点和直接连接。位级核对设有遍历上限，复杂依赖超出上限时保留原有保守判断。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建完成，921 项 CTest 全部通过。
- 定向用例覆盖单比特与多比特中间级读出、CDC-004 单独豁免、两个命中的单独复核，以及读出已满足两级的项目。两条打包移位链仅使用末级位 2 和 5 时通过验收，实际接入位 4 后继续报告 CDC-002。
- 将真实 SURF 工程的本地分析副本设为三级。FIFO 两条指针路径识别为三级，未新增 CDC-002。PGP3 的 `SynchronizerEdge` 将两级同步后的 `syncData` 同时用于延迟寄存器和边沿逻辑，新增一条独立的 CDC-002。
- 109 个 SystemVerilog 与 VHDL 固定配置的 Strict CDC 判定一致。16 个 SURF 配置共恢复 220 条路径的同步结构识别，跨域路径总数一致。PGP3 核心去除 11 条误报的 CDC-002，并因正确追踪同步链末级而报告 4 条 CDC-005 汇聚风险。仍需复核的协议假设继续参与严格验收。更新并逐项验证了 16 条 SURF 语料断言，其中 11 条诊断计数调整对应策略 68 已存在的 `CDC-UNDRIVEN` 警告。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。打包 CLI 通过六个定向用例，ad hoc 签名的 Cocoa 应用验证了局部豁免仍阻断验收及预期的通过情况。Cam2DVI 默认 60 Hz 整板配置仍报告 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/bit-fanout-packages"
```
