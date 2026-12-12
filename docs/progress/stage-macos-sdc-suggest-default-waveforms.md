# macOS 默认主时钟波形与分频建议

基线为本地提交 `ed09e55`。`create_clock` 省略 `-waveform` 时，已声明的基础时钟有标准默认波形。旧版建议要求显式波形才能计算启动边沿，在默认波形下会漏掉下降沿分频，或把初始为高电平的翻转分频器回读成零相位。[Vivado 默认波形](https://docs.amd.com/r/2026.1-English/ug903-vivado-using-constraints/About-Clocks?contentId=zaI_bf~sjWqPJbIj7MPIXA)

建议 SDC 按已声明主时钟的默认边沿及已知寄存器初值计算启动波形。已知周期但波形待确认的推断或生成时钟继续使用原审查规则。Strict CDC 策略沿用 249。[Vivado 生成时钟边沿定义](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Example-Two-Division-by-2-With-the-edges-Option)

## 独立仿真与回读

Icarus Verilog 13.0 驱动周期 10 ns、首个上升沿和下降沿相隔 5 ns 的主时钟。时间相对于首个主时钟上升沿。下表列出仿真测得的第一个上升沿和随后的下降沿，默认模式及 Quartus 皮秒模式回读得到相同结果。

| 分频器 | 周期 | 第一个上升沿和随后下降沿 |
|---|---:|---:|
| 初始为零的上升沿翻转 | 20 ns | 0 ns、10 ns |
| 初始为一的上升沿翻转 | 20 ns | 10 ns、20 ns |
| 初始为零的下降沿翻转 | 20 ns | 5 ns、15 ns |
| 初始为一的下降沿翻转 | 20 ns | 15 ns、25 ns |
| 反相主时钟下初始为零的翻转 | 20 ns | 5 ns、15 ns |
| 初始为零的加计数器最高位 | 80 ns | 30 ns、70 ns |
| 初始为二的减计数器最高位 | 80 ns | 20 ns、60 ns |

使用 Sipeed 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16` 的 Cam2DVI `cmos_8_16bit.v` 原样搭建独立对照。测试封装以 5.88 ns 主时钟驱动原模块，并在下游用 `de_o` 采样。两版回读都保留异步分频控制诊断及一条跨域路径，建议仍标记该分频器待复核。[原始工程及许可证](stage-sdc-clock-group-continuation.md)

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
iverilog -g2012 -s tb -o sim.vvp top.v tb.v
vvp sim.vvp
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 181 个用例及 2,834 条断言。测试包含显式不对称主波形、标准默认波形、上电状态未知的分频器及没有波形证据的振荡器主时钟。

完整 CTest 通过 1,051 项，用时 36.04 秒。只读挂载 DMG 后，包内 CLI、HTML、Cocoa 和 SDC 回读通过三组用例。200 时钟 JSON 对照、800 时钟关系矩阵和桌面后台报表导出通过。CLI 与桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及原始 Cam2DVI 整板。排除运行和启动时间后，110 项的分析 JSON、诊断顺序、退出码和建议 SDC 均与基线一致。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `831ba9f57df44d637baaa7881b3f5c3253cc5dfc9313d4c800424139008e8f76`。
