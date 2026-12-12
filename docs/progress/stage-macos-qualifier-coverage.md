# 按实际控制位核对数据限定覆盖

基线为本地提交 `ace86c1`，OpenCDC 0.96.1、Strict CDC 策略 74。一个打包寄存器的第 2 位在三级同步后驱动多路选择，第 3 位提供备选数据。基线把这两个角色合并，导致合格控制被拒绝。另一个复现只对四位跨域数据中的两位使用多路选择，基线仍将整条路径归类为限定数据。

策略 75 分别追踪选择、索引和数据引脚。来自同一个同步路径的证据须覆盖分组跨域的各个接收位。共享使能可一次满足整条路径的覆盖要求。仅当跨域来源本身只经过选择或索引时，才把备选值作为限定候选。达到同步级数是结构条件，数据稳定性、请求保持和应答时序仍需复核。

## macOS 验证

- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，本机 921 项 CTest 全部通过。
- 六个定向用例覆盖合格选择和备选数据共用寄存器、同步位只作备选数据、提前使用同步级、总线部分位绕过选择，以及同一跨域来源只作选择或同时作数据。两个有完整限定证据的用例报告 `qualified-data`，其余四个保留 CDC-003。
- 按三级同步要求对照 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3。各路径的同步器类型与策略 74 一致。
- DMG 和 tar.gz 通过 SHA-256 校验。打包 CLI 和采用 ad hoc 签名的 Cocoa 应用验证六个定向用例。默认 60 Hz 的 Cam2DVI 整板保持 20 个时钟、7,006 个已解析寄存器、243 条跨域路径及相同路径详情。


## 真实工程对照

以策略 74 和 75 的本机 CLI 分别对同一份固定源文件和约束运行 `analyze --require-clean --json --suggest-sdc`。109 个配置的严格验收最终判定、诊断、时钟分析、路径总数和建议 SDC 一致，101 个配置的报告除策略版本外一致。其余八个配置的分组如下。

| 工程配置 | 路径分类变化 |
|---|---|
| MiSTer NES、SNES、C64、Genesis | 每个配置五条 IIR 系数路径恢复报告 CDC-003。音频样本的同步位 `cl2` 参与 IIR 运算，系数是来自另一时钟域的独立输入。 |
| MiSTer ao486 | 帧缓冲的 `FB_EN`、`FB_BASE` 和 `FB_FMT` 到缩放器 `o_off` 的三条路径恢复报告 CDC-003。 |
| Microwatt 两套 Arty 约束 | 每套配置有 24 条 JTAG 请求下游路径失去握手分类，五条改为报告两级同步结构并保留组合输入相关检查。173 条路径中满足同步条件的数量由 170 降到 141。 |
| Ibex Arty | 三条 DMI 请求下游路径缺少整条分组的同步控制证据，保留 CDC-003 和未知时钟关系待复核。 |

Microwatt 和 Ibex 的 DMI 实现使用请求和应答。报告针对最终接收路径检查结构证据，不能据此确认整个调试协议的稳定性。语料脚本的受影响八项已用实际输出复核。Microwatt 和 Ibex 的既有警告总数分别为 397 和 5，这次同时校准了相关语料脚本中的计数。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/qualifier-select-packages"
```
