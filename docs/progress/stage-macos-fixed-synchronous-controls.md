# 固定写使能与同步复位

基线为本地提交 `ea135be`，OpenCDC 0.96.1、Strict CDC 策略 35。缩减 Verilog 工程使用两个停钟寄存器产生已知的高、低电平，经组合逻辑送到写使能和同步复位。基线报告四个无驱动依赖，并把写入始终关闭的寄存器输出当作跨域数据。

策略 36 在 CDC 依赖图中为写使能、同步复位与异步复位使用同一项已证明电平。写使能为零时，普通数据及不可能变化的输出退出依赖。写使能为一时，保留数据路径。同步复位按极性判断，且在写入关闭时仍可以更新寄存器。无法证明固定电平时保留依赖和诊断。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**894/894 项 CTest** 通过，含固定和动态控制的 CLI 与 Qt 严格验收。
- 固定控制用例移除四条无驱动告警和一条起自 `top.closed` 的虚假跨域路径。保留 `top.launch` 到 `top.opened` 的数据路径，以及 `top.live_reset` 到 `top.live` 的同步复位路径。两条路径按指纹核对，除显示编号外均与基线一致。CLI 因这两条真实违规路径仍退出 3。
- 将电平来源改为由活动时钟驱动后，四条无驱动告警及三条跨域路径仍在报告中。
- 初次候选在 BrianHG-DDR3 的反馈网络中反复搜索无法完成的证明，CV 配置超过了 9 秒的单项观察窗口。最终候选在一次求值中复用未完成的搜索，发现新电平或从更浅的路径进入时重新求值。三个原始 CV、DECA Demo 和 DECA HWREGS 配置的完整命令耗时分别为 0.94、0.89 和 1.11 秒，时钟分析均在 21 毫秒内完成。三个配置的分析与策略 35 基线一致。回归覆盖同一复合门内受固定电平截断的双向反馈和仍然活动的时钟环路。
- 最终候选对比 109 个 SystemVerilog 和 VHDL 工程配置。除策略版本号外，时钟分析、CDC 路径、诊断及验收结论均与基线一致，`CDC-UNDRIVEN` 诊断总数均为 2,858。
- 已生成 arm64 DMG 和 tar.gz。DMG 完整性、本地签名和两个归档的 SHA-256 均通过验证，打包后的 CLI 与原生 GUI 对固定及活动控制给出一致的验收结论。Cam2DVI 默认 60 Hz 整板报告与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/fixed-sync-packages"
```
