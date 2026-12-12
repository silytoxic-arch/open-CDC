# macOS 跳过输入的采样证据

基线为 `f79a994`，Strict CDC 策略为 266。桌面版的 **Skipped Connections** 与 HTML 报告显示未约束主输入的具体位及目标寄存器的采样时钟和边沿。JSON 在现有连接条目增加 `sourceBitRanges`、`sourceBitsComplete` 和 `captureClocking`，并保留原有来源名称、节点、位置和跳过原因。连续位合并显示，稀疏位保留间隔。时钟未解析时保留未解析状态。超过现有依赖追踪预算时会标记位证据不完整。外部发起时钟归属和时延仍须由工程约束提供。

Colorlight 使用 GPL-3.0 的 `bbawj/fpga-web` 提交 `ed4bd598986f767e80843a0399f815a6d265e94e`。目标为 ECP5-25K、CABGA256、速度等级 7，顶层 `top`，配置为 `SYNTHESIS=1`、`DEBUG=1`、`TCP_ECHO_EN=0`。`phy0_rxd[3:0]` 的四个数据位及 `phy0_rxctl` 分别列出了 `phy0_rxc` 的上升沿和下降沿，共十条可定位到 RTL 的接收记录。原 LPF 第 68 行声明了接收时钟，接收数据和控制仍缺少输入时序。整板仍有 118 条内部跨域与两条输出跨域记录，严格验收退出码为 5。 [原始 LPF](https://github.com/bbawj/fpga-web/blob/ed4bd598986f767e80843a0399f815a6d265e94e/pinout.lpf#L62-L80) · [ECP5 DDR 输入文档](https://www.latticesemi.com/api/document/download?id=50467#page=68)

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
opencdc analyze colorlight.ocdc.json --quiet --require-clean --json colorlight.json --html colorlight.html
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向用例验证了升序声明的总线、部分位已有输入时序时的稀疏依赖、连续范围合并、上升沿与下降沿，以及没有可解析时钟的目的寄存器。原有缺失域计数与源文件跳转继续通过同一用例核对。

8,193 位归约的定向 CLI 用例触及现有源位追踪预算，JSON 和 HTML 标记位证据不完整，同时保留已解析的上升沿。完整 CTest 通过 1,090 项。只读挂载的 arm64 DMG 通过映像校验与应用签名检查。包内 CLI 和 Cocoa 界面验证了跳过输入证据，包内 CLI 另核对了 Colorlight 的十条双边沿接收记录。安装包 SHA-256 为 `b1a102653cf2e89624e5e34d34a0958104d916e32ca4b7f7a3b7a12ee36f7a38`。

最终 CLI 与基线对照了 110 个固定工程配置。归一化运行时间并移除本轮新增的三个证据字段后，原有 JSON、诊断顺序、退出码及建议 SDC 全部一致。87 个配置的 6,579 条跳过输入记录中的采样证据均与各自目标寄存器的时钟记录一致。85 条记录标记了不完整的源位追踪。
