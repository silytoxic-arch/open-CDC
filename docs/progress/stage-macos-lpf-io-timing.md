# macOS Diamond LPF I/O 时序

基线为 `229b89f`，Strict CDC 策略为 262。`INPUT_SETUP` 和 `CLOCK_TO_OUT` 可以用 `CLKPORT` 或 `CLKNET` 为命名数据端口选择唯一参考时钟。绝对建立时间在已验证周期上求差，`INPUT_DELAY` 与 `OUTPUT_DELAY` 使用原始的外部时延。输入 `HOLD` 和输出 `MIN` 作为单独的保持检查。转换使用既有 SDC 解析和延迟验证，保留物理参考的极性及原始 LPF 行号。端口组、隐式虚拟时钟、`CLKOUT PORT` 转发参考以及 `PLL_PHASE_BACK` 和 `CLK_OFFSET` 等选项仍需复核。 [Lattice Diamond 至 Radiant 迁移指南](https://www.latticesemi.com/-/media/LatticeSemi/Documents/UserManuals/RZ2/Radiant22_1_Migration_Guide_Diamond.ashx?document_id=53200#page=59) · [Lattice Diamond 约束参考](https://manualzz.com/doc/o/nfpgm/lattice-3.4-help-diamond-help-constraints-reference-guide) · [Intel Timing Analyzer 最小 tCO 计算](https://cdrdv2-public.intel.com/653790/quartusii_handbook_10_1_0.pdf#page=1409)

## 原工程对照

上游 `bbawj/fpga-web` 固定为 `ed4bd598986f767e80843a0399f815a6d265e94e`，GPL-3.0 许可证。整板采用默认 `top` 与 `TCP_ECHO_EN=0`，ECP5-25K、CABGA256、速度等级 7，使用原始 `pinout.lpf`。在本地清单中按默认硬件分支打开 `SYNTHESIS` 和 `DEBUG`，按综合入口避开独立的调试顶层和未接入的 QUIC 草稿。原始 RTL 和 LPF 保持原样。 [固定 LPF](https://github.com/bbawj/fpga-web/blob/ed4bd598986f767e80843a0399f815a6d265e94e/pinout.lpf) · [构建配置](https://github.com/bbawj/fpga-web/blob/ed4bd598986f767e80843a0399f815a6d265e94e/Makefile) · [许可证](https://github.com/bbawj/fpga-web/blob/ed4bd598986f767e80843a0399f815a6d265e94e/LICENSE)

| 对照 | 结果 |
|---|---|
| SPI 边界 | 使用原始 `spi_master` 与 `synchronizer` RTL、薄顶层及原始 LPF 的第 8、10、20–22 行。`flash_miso` 的参考为 `spiclk`，相同域采样从跳过连接中移除。`flash_cs` 和 `flash_mosi` 均从 `spiclk` 域发起，LPF 指定 `sysclk` 参考，两条输出都进入未确定关系的核验。16 个寄存器的时钟全部解析。 |
| 整板结构 | `IB`、`PDPW16KD` 和 `DELAYG` 类型仍需建模。对照双方使用相同的 `--blackbox-unknown` 查看其余逻辑，108 条内部路径逐项一致，并新增 4 条 I/O 核验记录，涉及两个 SPI 输出和 `phy0_txc`。 |
| 原始约束行 | SPI 输出检查定位到第 20、21 行，`phy0_txc` 输出检查定位到第 185 行。第 83、84 行的 RGMII `CLKOUT PORT` 子句仍在原行提示核验。 |

在 SPI 边界给定 8 ns 周期，MISO 的建立和保持预算分别转换为 2 ns 和 −1.5 ns，两路 SPI 输出的建立预算转换为 2.3 ns。CDC 使用参考时钟、边沿和检查范围定位跨域关系。器件、PCB 走线及传播延迟仍由布局布线后的 STA 核验。

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
build/bin/opencdc_tests '[lpf],[constraints],[clock],[cdc],[engine]'
build/bin/opencdc analyze spi-boundary.ocdc.json --require-clean --json spi.json
build/bin/opencdc analyze colorlight.ocdc.json --blackbox-unknown --require-clean --json colorlight.json
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向检查通过 383 个用例及 6,907 条断言。CLI 回归检查时钟声明出现在约束之前和之后的情况、反相网络的边沿、未匹配参考，以及无法转换的转发输出。反相参考从 `clk` 上升沿切换到下降沿，对应输出路径指纹也随物理边沿变更。

完整 CTest 通过 1,084 项。macOS arm64 安装包通过应用签名、映像校验和 SHA-256 校验。只读挂载后用包内 CLI 复查 Colorlight 和 SPI 边界报告，用 Cocoa 界面复查分析、时钟矩阵及后台报告导出。`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `74159d2a8961f7abb875f60d4973c6be7ea8fe7932de9f81afa50e73f21ec415`。

对 110 个固定工程配置运行 `opencdc analyze <project> --quiet --require-clean --json <report> --suggest-sdc <sdc>`。扣除运行时间和 Strict CDC 策略版本变化后，全部报告、诊断顺序、退出码与建议 SDC 均与基线一致。
