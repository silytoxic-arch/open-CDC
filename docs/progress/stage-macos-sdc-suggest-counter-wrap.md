# macOS 同步回绕计数器时钟建议

基线为本地提交 `dda711c`。计数器在时钟边沿递增，到达固定终值后同步归零。旧版能识别其时钟来源，但只有人工复核提示，无法导出确定的生成时钟边沿。

从寄存器的比较和更新逻辑核对完整计数范围。计数器按固定步长递增，初值须位于有效计数范围内，选中的位须在重复波形内有且仅有一次上升和一次下降。用主时钟的已知边沿计算启动相位和高电平时长，再导出 `create_generated_clock -edges`。下游分频器可以继续使用已核验的上游波形，包括上游上电为高时先到达的下降沿。Strict CDC 策略沿用 249。

多脉冲间隔不均、终值可由外部信号改变、上电值未知、初值在计数范围外、加载非零值或缺少主时钟波形的情况继续提示人工复核。生成边沿须在 SDC 解析器支持的整数范围内。

## 仿真与回读

Icarus Verilog 13.0 从第一个主时钟上升沿计时，主时钟周期为 10 ns。用包内 CLI 在默认和 Quartus 皮秒模式导出并回读以下时钟，验证 HTML 也包含相同建议。

| RTL 时钟 | 第一次上升和下降 | 周期 | 回读 |
|---|---|---|---|
| `mod3[1]` | 10 ns、20 ns | 30 ns | `-edges {3 5 9}` |
| `mod10[3]` | 70 ns、90 ns | 100 ns | `-edges {15 19 35}` |
| `mod11[1]` | 上升沿先后间隔 40 ns、40 ns、30 ns | 多脉冲 | 人工复核 |

用独立状态序列枚举回绕值 1 到 128、八个选定位及所有有效初值，66,048 组的单脉冲判断与边沿公式均一致。回归测试另外覆盖下降沿触发、上电为高并驱动下游分频、同一计数范围内较快的规则低位、条件使能及无波形的主时钟。

把十分频的终值比较提取为具名信号后，IR 将其识别为寄存器同步复位，导出仍为 `-edges {15 19 35}`。

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 195 个用例及 3,557 条断言。

完整 CTest 通过 1,065 项，用时 36.08 秒。只读挂载 DMG 后，包内 CLI 的 SDC 和 HTML 导出及回读、Cocoa 后台导出、200 时钟 JSON 和 800 时钟矩阵均通过。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `4ef0c56955d7e431402a09e8687a809667037b3974ba5e4104e428b7c642c8ab`。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及 Cam2DVI 整板。排除启动和运行时间后，110 项的分析 JSON、诊断顺序、退出码和建议 SDC 均与基线一致。Cam2DVI 整板包含 243 条 CDC 路径。
