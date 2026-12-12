# 按实际源位验证同步总线控制

基线为本地提交 `58e01d9`，OpenCDC 0.96.1、Strict CDC 策略 77。数据寄存器使用同步总线的一个位与本地条件做或运算时，基线根据同步路径的总线宽度跳过了放行极性检查。本地条件可单独放行，基线仍报告限定数据。

策略 78 对来自同步总线的单个位使用同样的放行极性和边沿验证。向量关系式可提供结构证据，前提是放行需要该关系式，且一个操作数实际依赖同一同步路径上至少两个不同的源位。重复拼接一个源位仍只提供一个位的证据。向量比较的结构识别继续保留数据稳定性和协议复核条件。

## macOS 验证

- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建和 921 项本机 CTest 全部通过。
- 六个定向用例覆盖同步总线单个位的与门和或门、独立位的向量比较、比较再经与门和或门、以及复制同一位的比较。三个存在充分控制证据的用例报告限定数据，另外三个保留 CDC-003。同步总线已有的位间一致性待复核项继续可见。
- 按三级同步要求复查 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3，各路径的同步器类型与策略 77 一致。
- DMG 和 tar.gz 通过 SHA-256 校验。打包 CLI 和采用 ad hoc 签名的 Cocoa 应用验证六个定向用例。默认 60 Hz 的 Cam2DVI 整板仍为 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径，路径详情一致。

## 真实工程对照

以策略 77 和 78 的本机 CLI 分别对固定工程运行 `analyze --require-clean --json --suggest-sdc`。109 个配置的严格验收最终判定、诊断、时钟分析、路径总数和建议 SDC 均一致。四个配置的 CDC 详情有变动。

| 工程配置 | 报告变化 |
|---|---|
| Chiplab | `ren_r` 和 `cachenf_2r` 的控制路径恢复单级采样分类。接收控制的状态和缓存条件可独立驱动这两个寄存器的更新。 |
| MiSTer ao486 | 两条跨域恢复普通路径分类，目的端为 `old_rst` 和缩放器偏移 `off_v`。 |
| Microwatt 两套 Arty 约束 | 每套配置十条路径恢复普通跨域分类，五条改用直接参与控制的 JTAG 请求 `jtag_req_1` 并关联应答。 |

四项受影响的语料检查均按实际输出复核。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/qualifier-vector-packages"
```
