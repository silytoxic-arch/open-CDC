# macOS 真实工程回归

本阶段从 `bbbf65e` 恢复本机 SystemVerilog 和 VHDL 语料脚本的验收。OpenCDC 继续使用 0.96.1、Strict CDC 策略 182。更新了回归夹具、脚本和预期检查，分析器与两种安装包沿用原构建。

## 大报告匹配

在 macOS 自带的 Bash 3.2 上，旧脚本将整份报告保存在一个字符串中并逐个替换换行。实际运行卡在 Shell 子进程，设计分析已经结束。改用字节级 `tr` 后保留原有匹配输入与正则语义。124,138 字节的复现报告在旧实现中超过 60 秒，在新实现中约 0.013 秒。另以 9,757 字节的报告核对两种方法的输出逐字节相同。

## 夹具和预期

- PULP AXI 夹具从原始包使用请求与响应类型及赋值宏，两侧的输入都声明到各自的时钟域。旧夹具有 45 条真实悬空输入告警。接线后 52 条跨域的发射寄存器、捕获寄存器、时钟域和同步器分类一致，保留 20 项协议待核验及 2 条风险路径，Strict CDC 仍阻断。上游 AXI 与 common_cells 输入保留脚本内的固定提交。
- SERV、iCE40 USB、Ibex 与 ULX3S Spectrum 的语料没有完整的固件构建输出。正则直接检查缺少的镜像诊断。BrianHG DDR3 三个原始项目继续要求报告 `HDMI_TX_INT` 的输入端口延时错误，沿用多写入存储器阶段核验过的 56、40 和 164 条路径。 [BrianHG 路径核查](stage-macos-memory-write-coverage.md)
- MiSTVGA 保留 329 条路径、XCVR 内部引脚未匹配和未验证分频参考诊断。直接导入 OV13850 原始 XPR 的配置保留 66 条路径。PHASER 的空通过点使对应 false path 跳过，空多周期选择继续告警。USB2Device 的 6 条复位违规仍需报告。 [MiSTVGA 初值核查](stage-macos-verilog-initial-storage.md) · [MIG 工程与配置](stage-macos-xci-block-memory-width.md)
- SURF 两个 XAUI 配置仍对 `bypDrop` 报警。该 VHDL 信号初值为 0，当前配置禁用了唯一会写入它的旁路 FIFO。两个 CAUI-4 配置中的 `rxAxis` 具有静态记录初值，CMAC 只写入部分字段和切片，保留了六条未驱动诊断。两个案例给 VHDL 初值和部分驱动提供了可复现的工程输入。 [XAUI 旁路实现](https://github.com/slaclab/surf/blob/f0b5e3a7b5ab191be1cb5f4453e418299181c9d8/ethernet/EthMacCore/rtl/EthMacRxFifo.vhd#L121-L152) · [CAUI-4 字段连线](https://github.com/slaclab/surf/blob/f0b5e3a7b5ab191be1cb5f4453e418299181c9d8/ethernet/Caui4Core/gtyUltraScale%2B/rtl/Caui4GtyIpWrapper.vhd#L934-L938)

VHDL 最小复现用一个带初始化的状态位和一个仅低四位被写入的记录。禁用旁路时报告 3 条未驱动告警，启用旁路后剩 2 条。IR 中仍有记录字段的初值和低位赋值，可用于核对后续修改是否保留了实际驱动。

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。完整 CTest 在本机通过 996 项，含 GUI 与安装冒烟测试。受限环境拦截 Qt 的 CPU 特性查询，原生运行后确认通过。

SystemVerilog 与 VHDL 脚本均返回 0，共覆盖 109 个项目配置。SystemVerilog 还通过 Gowin FIFO、帧缓冲和 Cam2DVI 三项独立验证。VHDL 还通过 30 个 SURF 收发器 XCI 和 13 个 Digilent FIFO XCI 检查。解析阶段通过 2,386 个样本文件，四个预期拒绝的样本按原有检查验证。现有 macOS arm64 DMG 与 TAR.GZ 均再次通过 SHA-256 校验。

在本轮工作树根目录使用已配置的 Release 构建和固定提交的语料缓存。

```sh
build_dir=../macos-local/build
corpus_root=../..
LC_ALL=en_US.UTF-8 cmake --build "$build_dir" --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir "$build_dir" -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
