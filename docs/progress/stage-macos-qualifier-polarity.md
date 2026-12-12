# 验证单比特数据限定的放行极性

基线为本地提交 `37be6c2`，OpenCDC 0.96.1、Strict CDC 策略 76。同步请求与本地条件做或运算时，本地条件能单独放行高电平数据分支。基线把选择信号依赖同步请求视为充分的结构证据，也把共享使能中的同类条件识别为限定。

策略 77 以数据实际通过的选择值或使能值为起点，验证它是否要求同步请求处于特定电平。低电平选择分支会使用反向条件。例如或门输出为 0 时，两个输入都必须为 0。通过本地寄存器派生的控制继续按配置的级数追踪，复位可单独装入活动值时保留待复核结论。边沿检测可用已达到要求级数的请求及其同域延迟采样作为证据，识别要求延迟寄存器连续采样且复位一致。位向量指针和索引沿用结构证据。数据稳定性和事件采样间隔仍需复核。

## macOS 验证

- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建和 921 项本机 CTest 全部通过。
- 十个定向用例覆盖与门和或门的两种选择极性、本地信号异或、寄存器共享使能、经本地寄存器派生的使能，以及同步请求和延迟样本的异或边沿检测。五个存在本地绕行的用例保留 CDC-003。其余五个保持限定数据并阻断待验证的协议。
- 实际工程中，ADI FMCOMMS2 保持 78 条跨域和 77 条已同步路径，RGMII 保持两套异步帧 FIFO。按三级同步要求对照 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3，各路径的同步器类型一致。
- Digilent 的独立握手示例、USB2 和 Zmod Scope 语料分别保持 7、127 和 18 条已同步路径。边沿判断也可通过布尔比较和常量分支表达。
- DMG 和 tar.gz 均通过 SHA-256 校验。打包 CLI 和采用 ad hoc 签名的 Cocoa 应用验证十个定向用例。Cam2DVI 整板仍为 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径，路径详情一致。


## 真实工程对照

对 109 个固定工程配置分别用策略 76 和 77 的本机 CLI 执行 `analyze --require-clean --json --suggest-sdc`。严格验收最终判定、诊断、时钟分析、路径总数和建议 SDC 均一致。13 个配置的 CDC 详情有变化。

| 工程配置 | 报告变化 |
|---|---|
| MiSTer Template、NES、SNES、Atari800、C64、Genesis | 每套配置有 11 条缩放器相关路径恢复普通跨域分类。原先使用的候选包括帧结束同步、写同步和视频状态信号。 |
| MiSTer ao486 | 318 条路径恢复普通跨域分类，其中 307 条原先引用 VGA 复位同步位。像素时钟进程的本地条件 `~vga_f60` 可经或门单独放行。 |
| MiSTVGA | 六条缩放器路径的帧结束控制证据不足，恢复普通跨域分类。 |
| Chiplab | 11 条发送状态机相关路径失去基于 `tireq_r2` 的握手分类。 |
| Microwatt 两套 Arty 约束 | 每套配置 21 条路径失去握手分类，15 条改为限定数据，四条报告原有的两级同步结构。 |
| f32c | 一条帧缓冲指针路径报告单级采样。 |
| Corundum | 两条异步 FIFO 路径改用各自的写指针更新信号作为限定，四条两级同步路径更新了结构交叉引用。 |

语料脚本受影响的 13 项均已按实际输出核对。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/qualifier-gate-packages"
```
