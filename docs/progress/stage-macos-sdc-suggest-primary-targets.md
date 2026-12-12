# macOS 输入时钟端口回读

基线为本地提交 `9e73b9e`。Verilog 转义标识符 `\a[1]` 与总线 `a` 的第 1 位可以在同一设计里驱动不同的时钟域。旧导出为两个来源生成相同的端口选择器，回读时有一条时钟声明被覆盖，一条跨域路径随之消失。旧导出还将非打包数组时钟的内部位偏移用作 SDC 端口名，导致工具找不到这些端口。

建议 SDC 与约束解析器使用同一组展开后的端口位名称。导出前核对选择器指向唯一实际位。无法区分的同名端口和依赖它们的分频器进入人工复核。SystemVerilog 单维非打包数组的标量或位向量元素，以及 VHDL 单维向量数组，保留声明的元素索引和方向。反相分频建议的顶层主时钟参考也使用这个核对。模型未保留足够索引信息的复合端口保持待复核。Strict CDC 策略沿用 249。

## 独立仿真与回读

Icarus Verilog 13.0 确认转义端口在 5 ns 触发源寄存器、总线位在 10 ns 触发目标寄存器。候选 SDC 对两个同名目标给出复核提示，安全的相邻位 `a[0]` 仍可导出。回读保留了该跨域路径及其未知时钟关系。直接使用 `get_ports {wide[0][5]}` 的输入约束也绑定到正确的位。

| 对照 | 回读结果 |
|---|---|
| SystemVerilog 单位向量、标量数组、非零起始的向量数组 | 4 个时钟绑定到原端口位 |
| 同一 SystemVerilog 设计在 Quartus 皮秒模式下 | 4 个端口位选择和 10 ns 占位周期正确 |
| VHDL 数组，元素向量声明为 `4 to 5` | 两个时钟分别绑定 `clocks[0][4]` 和 `clocks[1][5]` |
| SystemVerilog 数组位驱动反相分频 | 主时钟为 `pins[1][4]`，生成时钟为 20 ns，回读边沿为 5 ns 和 15 ns |

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
iverilog -g2012 -s tb -o collision.vvp top.v collision-tb.v
vvp collision.vvp
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 185 个用例及 3,156 条断言，另核对了升序和降序范围、同名目标的下游分频器与独立时钟分组。

完整 CTest 通过 1,055 项，用时 36.68 秒。只读挂载 DMG 后，包内 CLI、Cocoa、HTML 和 SDC 回读通过五组对照。200 时钟 JSON 对照、800 时钟矩阵与桌面后台导出通过。两版对 800 个无约束输入时钟输出的建议 SDC 也逐字节一致。CLI 和桌面应用的最低部署目标为 macOS 15.0，镜像完整性、应用签名和 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `9fddbe8c72457f9b7868c2ab083e914743789d33cc50fe78bed943cad6f24a6b`。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置和 Cam2DVI 整板。排除启动与运行时间后，110 项的分析 JSON、诊断顺序、退出码和建议 SDC 均与基线一致。Cam2DVI 整板对照包含 243 条 CDC 路径。
