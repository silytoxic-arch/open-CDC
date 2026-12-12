# macOS Tcl 时钟波形与占空比重定义核验

以本地提交 `0ae992c` 和 Strict CDC 策略 241 为基线。Quartus Tcl 的 `get_clock_info -waveform` 和 `-duty_cycle` 可以为条件、循环和数值约束提供参数。如果后续声明改变波形或使其失去核验依据，旧版仍保留依赖原读数的约束。这个问题可以在周期保持 40 ns 时出现。

策略 242 复用 [周期重定义阶段](stage-macos-clock-period-rebind.md) 的重新求值流程。OpenCDC 比对 Tcl 实际读取的边沿列表或占空百分比。读取已失效时，`CON-TCL-DEFERRED-CLOCK-SHAPE` 记录受影响的时钟及属性，重新读取时将该值延期。仍可核验且结果相同的查询保持有效。若重新求值进入不同分支，出现新的过期周期、波形或占空比，最后一遍会延期所有这些时序查询。覆盖范围为工具已有的 `get_clock_info` 时序查询形式。

| 定向用例 | 策略 241 | 策略 242 |
|---|---|---|
| 40 ns 时钟的下降沿从 8 ns 改为 16 ns | 互斥分组生效，旧的 8 ns 限值仍存在 | 保留跨域路径，旧限值待核验，新查询得到 16 ns |
| 40 ns 时钟的占空比从 20% 改为 40% | 互斥分组生效，旧的 20% 读数仍用于约束 | 保留跨域路径，旧读数待核验，新查询得到 40% |
| 边沿从 `{0 8}` 移到 `{4 12}` | 波形和占空比读数均保留 | 波形读数待核验，20% 占空比继续有效 |
| 周期从 40 ns 变为 50 ns，已核验边沿保持 `{0 8}` | 波形读数保留 | 波形读数保留 |
| 采样时钟后置重定义使 Q 输出周期产生冲突 | 旧波形仍用于分组 | 波形待核验，跨域路径保留 |
| 派生时钟的母时钟下降沿从 6 ns 改为 12 ns | 新旧边沿均用于限值 | 旧读数待核验，新查询得到 12 ns |
| ADI 双路 RMII 后置参考时钟声明 | 2 条测试跨域路径 | 4 条测试跨域路径 |

RMII 对照沿用 [寄存器时钟周期阶段记录](stage-macos-register-clock-period.md) 的 ADI 提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f`、原始转换器 RTL 和重建封装。附加 Tcl 读取 RX 时钟的第一个下降沿。在后一个文件载入原始 20 ns 参考时钟声明后，原先确认的波形失去采样周期依据。恢复的封装测试路径为 `launch_a → receive_b` 和 `launch_b → receive_a`，计数使用默认未知关系策略。

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[clock],[constraints]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 160 个用例及 2,126 条断言。CLI 用例覆盖 ps 时间单位、等效声明、未核验波形，以及重读中新出现的周期和占空比。

完整 CTest 通过 1,042 项，用时 33.86 秒。只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，包内 CLI、HTML、JSON 和 Cocoa 桌面应用通过 10 个定向用例。200 时钟 JSON 对照、800 时钟关系矩阵和后台报表导出均通过。镜像完整性、应用签名和 SHA-256 均通过校验。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及 Cam2DVI 整板网表。排除运行时间、启动时间和验收策略版本后，110 项的退出码、完整 JSON、诊断顺序和建议 SDC 均与基线一致。

DMG 的 SHA-256 为 `624b4ede6881a66d280940131e699c8c7a6b7a6e62301ca1de52e6a2c7d68559`。
