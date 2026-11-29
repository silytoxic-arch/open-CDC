# 阶段 93：Intel Native PHY RX

2026-11-29，版本号尚未变更。RX 与真实封装检查已提交开发 PR；跨平台逐路径对比 CI 已执行并正确拦截不一致结果。

## 真实接口与依据

- `eraguzin-bnl/nEXO-WIB_Emulator`，提交 `2c777220ab53227404901dbd30660f15436917ef`，原始 `GXB_RX.vhd` 与 `GXB_RX.qip`。
- Arria V Native PHY 15.1，4 个 RX 通道、1280 Mbps，Standard PCS 启用字节反串化。封装内部 RX 总线为每通道 64 位，向用户提供每通道 16 位数据和状态。
- [Altera Transceiver PHY IP Core User Guide，表 13–19](https://cdrdv2-public.intel.com/654671/ug-01080-1_8.pdf)：恢复时钟来自接收数据；`rx_std_coreclkin` 驱动接收 phase compensation FIFO 读端。

## 本地实现

`altera_xcvr_native_av` 与 `_cv` 增加 RX 接口。每个通道产生独立的恢复时钟源，不根据 CDR 参考时钟推断同步关系或周期。Standard PCS 的 RX 数据在实际接入的 core clock 上建域；非 standard datapath 保留未知数据域。锁定、校准、信号检测作为异步状态。关闭的 TX/RX 不保留活动寄存器。

不建模串行解码、CDR 锁到参考模式、RX PMA 和重配置。未建模的端口/参数沿用显式诊断。本模型用于 CDC 接口建域，不能用于功能仿真或宣称验证了器件内部实现。

## 已取得的证据

- 原始 GXB_RX VHDL 与自写 Verilog 捕获顶层混合分析，未修改上游源文件：5/5 寄存器建域，0 错误、0 告警，四个恢复域到参考域的 4 条跨域路径全部可见。
- 完整 nEXO 顶层仍有原有 VHDL 标量/向量类型错误和缺失生成 IP，不能算整板验证通过。根目录未发现通用许可证，源代码仅下载分析，不复制进本仓库。
- 本地正反例覆盖 AV/CV、两个独立 RX 通道、无约束恢复时钟、等周期但显式异步的时钟、core clock 改为参考时钟后不产生伪跨域、关闭 RX 后无路径。
- 最终完整 CTest **702/702 通过**（7.96 秒），包括 nonstandard datapath 保守处理和 CV 参数转发。

## 待办

完成真实封装的可复现语料检查；重跑受影响语料；修复 CI 已确认的 NES Linux/macOS 路径差异；阶段 92/93 与发布验收仍未完成。

## 可复现真实封装检查

新增 `tools/ci/intel-rx-corpus.sh <bin-dir> <work-dir> [已有固定提交检出]`。默认仅从公开仓库下载锁定提交并分析；已有检出模式验证提交哈希后复用输入。脚本生成自写捕获顶层并直接读取原始 `GXB_RX.vhd`，断言无错误/告警、4 个独立恢复时钟到参考域的跨域路径、各路径未假定同步。使用本机已缓存原始检出，脚本运行退出 0。

原始封装的每通道 16 位有效数据取自 PCS word 的 0–7 与 32–39 位。现有 JSON `width` 定义为源位区间包络，因而为 40；脚本按已核对的封装布局断言 40，不把它误作 40 位有效数据。关闭 TX 的实现保留既有 `ch[i].clkout` 层次名，避免改变 TX 时钟约束/语料路径。

最终本机 CTest 再次 **702/702 通过**（7.05 秒）。当前 CI 仍在运行，当时 RX 改动暂存本地以等待该运行完整结束；四个平台成功后已提交。

## 发布验证进展

- 本地 Qt 6.8.3 SDK 仅放在 `build/qt-sdk`；Qt 的 CPU 特性检测在受限沙箱内错误报告 NEON 不可用，在允许读取系统特性的环境中同一工具正常运行，因此 GUI 构建/测试采用后者。
- macOS Release、最低系统 14.0、warnings as errors：完整 **715/715** 通过（9.02 秒），包含 GUI 与 Qt 安装部署烟测。
- 100k/1m 寄存器实测已补入 `docs/benchmarks.md`，测量环境、峰值 RSS 单位及限制均注明。
- 提交 `2d2b5f0` 的 macOS/Linux 核心及 Windows Debug/Release 均通过；NES 逐路径一致性门禁失败。
- Linux NES 对照确认为 556 条（58 已同步），macOS 为 572 条（58 已同步），不能改写基线掩盖。新增 `tools/ci/compare-nes.py` 对路径指纹、源/目标、时钟、引脚、宽度、判定及统计逐项比较，并准备接入 CI 的两个产物。脚本对相同报告成功，对删除一条路径的反例失败。

完整旧脚本 SV 回归现已退出 1：55 条检查打印 `ok`，2 条不匹配。两条分别是已确认的 NES 平台差异，以及已修正且单独验证通过的旧 PicoTiny quiet 输出检查。旧进程使用启动时脚本，未包含后来新增的 OV5640 条目；该条目已单独通过。仍须在平台问题解决后以最终脚本重跑，不能将本次状态称作全量通过。

平台证据来源：CI run `46263878467`，macOS job `141349459328`（路径摘要 SHA256 `45e39570b4abb0b4a565e77c3c44cd0767a21e5202e5ba39eb638a91cbfbc5f2`），Linux job `141349459624`（`781218c14cdfb3e2b074143aae69067bd810ae2c055208aaa07bb8784a7cb679`）。二者均完成，原始报告已作为 `nes-baseline-*` artifacts 上传。

本地 CPack 已生成 `dist/validation` 下的 DMG/TGZ（开发验证产物，版本仍显示 0.91.0，未发布）。从 TGZ 解包后，使用包内实际部署的 Cocoa 插件执行 GUI `--smoke-test`：通过，包含视图填充、CDC 结果和源码跳转。首次尝试 offscreen 失败，是因为现有 macOS 精简部署只保留 Cocoa、未包含 offscreen；改用发行包实际支持的 Cocoa 验证，没有为测试改变发行包内容。

## NES 差异定位与回归补充

下载两个平台的原始 JSON 后，确认 Linux 无独有路径，macOS 多出的 16 条均为 Sunsoft 5B 音频源寄存器到左右声道寄存器的路径。其余路径与寄存器建域统计一致。暂未判定哪一平台的依赖传播正确。新增初始化线网 ROM 的地址/门控传播回归及常量地址反例；本机完整核心测试 **703/703** 通过。自身分析器库启用 ASan/UBSan 后重跑 NES 未报告错误，结果仍为 572。下一次 CI 上传中间 IR，以比较依赖图的输入，不调整期望路径数。

后续总体验证与 NES 根因修复见 [阶段 94](stage-94.md)；本节保留 RX 开发时的历史证据与限制。最终平台状态见 [PR #1](https://github.com/silytoxic-arch/open-CDC/pull/1/checks)。
