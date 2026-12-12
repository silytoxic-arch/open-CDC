# macOS MachXO2 ODDRXE

基线为本地提交 `936eaad`。MachXO2 的 DDR x1 输出在 SCLK 上升沿采样两路数据，在下降沿传递第二路样本。文档给出的转发时钟用法为两路数据接相反常量。原语接口包含本地复位和 GSR 参数。 [MachXO2 数据手册](https://www.latticesemi.com/~/media/LatticeSemi/Documents/DataSheets/MachXO23/MachXO2FamilyDataSheet.pdf#page=23) · [MachXO2 高速接口技术说明](https://www.latticesemi.com/-/media/LatticeSemi/Documents/ApplicationNotes/IK2/FPGA-TN-02153-1-9-Implementing-High-Speed-Interfaces-with-MachXO2-Devices.ashx?document_id=39084#page=62) · [原语接口参考](https://manualzz.com/doc/24304004/lattice-fpga-libraries-reference-guide)

模型保留两个上升沿采样寄存器、一个下降沿传递寄存器和 DDR 输出选择。只有两路数据为相反的固定二值且本地复位固定为无效时，时钟分析才在采样后的工作时段复用 SCLK 的时钟身份和对应边沿。动态数据或动态复位驱动的输出若用作时钟，继续报告未解析状态。模型覆盖逻辑采样及本地复位的数字行为。芯片全局启动时序和 I/O 延迟仍由器件时序分析核验。Strict CDC 策略为 260。

## 原工程与对照

GW4302 REU 使用固定提交 `391c1f26c2505b70f76c73d130e8061e5d84b985`、`REU` 顶层、`impl1` 的 LSE 配置及 LCMXO2-640HC-4TG100C。原工程的 `REU.ldc` 和 `REU.lpf` 保持原样。其 SDRAM 时钟用 `ODDRXE` 从 C8M 转发，D0 接 0、D1 接 1、本地复位接 0。上游许可证提供 CC BY-NC-SA 4.0 和附有商标条件的 CC BY-SA 4.0 选项。 [固定项目配置](https://github.com/garrettsworkshop/GW4302/blob/391c1f26c2505b70f76c73d130e8061e5d84b985/cpld/REU.ldf) · [固定 RAM 控制器](https://github.com/garrettsworkshop/GW4302/blob/391c1f26c2505b70f76c73d130e8061e5d84b985/cpld/RAM.v) · [上游许可证](https://github.com/garrettsworkshop/GW4302/blob/391c1f26c2505b70f76c73d130e8061e5d84b985/LICENSE)

| 对照 | 结果 |
|---|---|
| REU 原工程 | 基线需要 `--blackbox-unknown` 才能继续分析。修复后直接打开工程即可分析，56 个寄存器的时钟均可解析。 |
| REU 时钟及跨域路径 | 保留 122 ns、976 ns 和 22 条跨域路径。22 条路径的时钟关系尚未确定，另有 7 个输入未分配时钟域，严格验收继续阻断。 |
| Verilog 和 VHDL 最小工程 | 分别检查正相、反相及数据路径。动态复位或数据输出用作时钟时仍报告未解析。 |
| Icarus Verilog 13.0 | 从当前源码提取模型独立运行 25 项检查，覆盖两路数据的上升沿采样、第二路下降沿传递、异步清零和时钟极性。 |

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
build/bin/opencdc_tests '[primitives],[lattice],[clock],[constraints],[cdc],[engine]'
iverilog -g2012 -s tb -o oddrxe.vvp oddrxe-model.v oddrxe-tb.v
vvp oddrxe.vvp
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

筛选测试通过 444 个用例及 7,878 条断言，完整 CTest 通过 1,079 项。从临时只读挂载点启动包内的 Cocoa 界面，直接打开 REU、导出并重新打开工程，核对 56 个寄存器及 22 条跨域路径。包内的 CLI 和 GUI 也通过 Verilog、VHDL、跨域矩阵和后台报告导出的检查。

使用 `opencdc analyze <project> --quiet --require-clean --json <report> --suggest-sdc <sdc>` 对照 110 个固定工程配置。扣除运行时间字段和 Strict CDC 策略版本从 259 到 260 的变化后，全部配置的分析报告、诊断顺序、退出码及生成的 SDC 均与基线一致。

`OpenCDC-0.96.1-macos-arm64.dmg` 通过应用签名验证、磁盘映像校验和 SHA-256 校验。文件 SHA-256 为 `c4f8b02d6221950cd86928c089ecdd1a15a74b092993ac64189021d38845dc96`。
