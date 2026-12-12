# macOS 建议 SDC 回读与时序参考

基线为本地提交 `f2bd392`。建议 SDC 可能调整推断时钟的名称，导致原有 I/O 延迟引用丢失或意外生效。追加声明即使保留同名，也可能落在原命名 `get_clocks` 查询的声明边界之外。回读后，I/O 边界或已声明的时序例外可能因此漏检。

导出检查直接时钟引用、带声明边界的命名查询、正则和嵌套命名选择器。可能改变分组、I/O 延迟参考或时序例外范围的声明会在建议 SDC 和 HTML 中标记待审查，并暂缓新异步分组。依赖物理端点且保持相同来源的查询仍可采用建议。对组合查询，导出在命名输入可能改变时先保留原约束，供人工确认后续筛选。Strict CDC 策略沿用 249。

| 回读用例 | 基线 | 候选 |
|---|---|---|
| `set_input_delay -clock {b[0]}` | 从三条寄存器跨域降到两条 | 保留三条 |
| 输出引用 `b[0]`，或用名称及正则查询该时钟 | 定时输出跨域消失 | 保留一条定时输出跨域 |
| 输出引用原本未匹配的 `b_0` | 建议声明使引用生效 | 引用保留待审查 |
| 输出使用 `[get_clocks b]` | 新增同名时钟后，旧查询失去参考 | 保留定时输出跨域 |
| 输出使用直接名称 `b` 或物理端口查询 | 建议添加 `b`，保留路径 | 建议添加 `b`，保留路径 |
| 假路径、仅数据最大延迟使用 `[get_clocks b]` | 源到目的的关系由异步变为未知 | 保留异步关系 |

整板对照沿用 Sipeed 提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16` 的 Cam2DVI 网表和原始约束。在独立的 SDC 中附加 `set_output_delay -clock {ddr_dqs[0]} -max 1 [get_ports {tmds_d_p_0[0]}]`，复现名称变化；该测试声明用于核对分析行为，板级时序要求以原始工程为准。旧版回读将 `ddr_dqs[0]` 改名为 `ddr_dqs_0`，定时输出跨域从一条变为零。候选回读保留这条输出跨域及 243 条寄存器跨域，其余三路 DQS 时钟声明仍可建议。详见 [原始整板配置和许可证](stage-sdc-clock-group-continuation.md)。

对 SURF 固定提交 `f0b5e3a7b5ab191be1cb5f4453e418299181c9d8` 的 PGP3 GTP7 和 161 MHz CAUI-4 配置，旧版建议分别在回读时新增 1 条和 2 条收发器引脚未匹配诊断。候选将涉及原时钟分组选择的声明标为待审查。两组回读分别保留 43 条和 2 条异步路径，均未出现这些新增诊断。详见 [SURF 配置和许可证](stage-macos-generated-clock-query.md)。

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 177 个用例及 2,713 条断言。另对 11 组定向工程逐项比较 SDC 回读前后的寄存器端点和定时输出。

完整 CTest 通过 1,047 项，用时 46.72 秒。分组成员未解析等已有的分组说明继续显示，新提示附在受影响的候选时钟位置。

只读挂载 DMG 后，包内 CLI、HTML、Cocoa 和 SDC 回读通过 11 组用例。200 时钟 JSON 对照、800 时钟矩阵和后台报表导出通过。CLI 与桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及原始 Cam2DVI 整板。排除运行和启动时间后，110 项的分析 JSON、诊断顺序及退出码均一致。96 项的建议 SDC 相同。其余 14 项均为 SURF 配置，逐行核对确认 22 条收发器时钟建议改为复核提示，并在分组段说明需复核现有选择器。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `9d5e86e61de9b4023d61fef10023075fe53d12e834161c069c8483923dbdf74e`。
