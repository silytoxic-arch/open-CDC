# macOS nextpnr 字面网络时钟目标

基线为本地提交 `c11dc68`。旧版把 nextpnr 网络名转换为 Tcl `get_nets` 模式。含 `?` 等字符的字面网络可能匹配其他信号，网络内部的点号也可能被当成层级分隔符。复现中的 `clk?` 被绑定到 `clkX` 的来源。iCEBreaker 的约束副本加入一个不存在的 `csi_rx_i.dphy_cl?` 后，旧版将它匹配到了 D-PHY 时钟，并把周期改成约 333.33 ns。

`.pcf` 和 `--pre-pack` 脚本现在直接提供网络名、周期及原始行号。解析器根据已展开的层级构造 Yosys 点分路径，按字面比较名称，并按声明顺序核对具体总线位。多个别名若都指向同一物理位，可以共享这个来源。同一名称若指向不同物理网络，或一个未索引的总线实际包含多个物理位，则提示歧义。未匹配和歧义目标都需要人工核验，涉及的生成时钟及分组建议暂缓导出。Strict CDC 策略为 254。

## 原工程与对照

CSI2Rx 使用固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937`，顶层 `top`，iCEBreaker 的 iCE40 UP5K，原始 RTL、`icecam.pcf` 和 `constraints.py`。拼写对照仅改动本地 Python 约束副本。 [原工程](https://github.com/daveshah1/CSI2Rx/tree/582f870d31404f58fffa557459b4c0dbd9b85937/verilog_cores/test/icebreaker) · [MIT 许可证](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/LICENSE)

| 目标 | 验证结果 |
|---|---|
| PCF 的字面 `clk?` | 25 MHz 约束只绑定到预期输入 |
| 升序向量 `bus_clk[2:3]` 的 `bus_clk[2]` | 50 MHz 约束只绑定到下标 2 |
| `u.clk` 同时匹配顶层字面名字及子实例网络 | 两处驱动不同则报告歧义，共用同一物理来源则接受 |
| iCEBreaker 的 `csi_rx_i.dphy_cl?` | 原 D-PHY 时钟保留 96 MHz，拼错的目标报告未匹配，五条 CDC 路径与原工程相同 |

周期现在直接由 MHz 转为 ns。iCEBreaker 原工程的 96 MHz 和 12 MHz 时钟保留了转换精度，避免了之前经 Tcl 文本往返时的 12 位有效数字舍入。

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
build/bin/opencdc_tests '[nextpnr],[constraints],[sdc-suggest],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 199 个用例及 3,886 条断言。

完整 CTest 通过 1,069 项，用时 32.56 秒。只读挂载 DMG 后，包内 CLI 通过字面标点、总线位、两类别名、iCEBreaker 的时钟周期、HTML 和建议 SDC 检查。Cocoa 后台导出、200 时钟 JSON 和 800 时钟矩阵通过。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `11c64fb963a50074d039d9d1908bd8484e48ef7be497dec94489ecab5bcb3f87`。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置和 Cam2DVI 整板。归一化运行时间和策略版本 253 到 254 后，109 项完全一致。唯一差异是 iCEBreaker 原工程的两项周期及对应的频率显示精度，逐字段复核确认其五条 CDC 路径、约束、退出码、诊断顺序及建议 SDC 均与基线一致。iCE40 RISC-V USB 工程一致，Cam2DVI 整板仍包含 243 条 CDC 路径。
