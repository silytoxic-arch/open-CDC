# macOS SDC 建议与被跳过的时钟分组

基线为本地提交 `a5dacba`。原有 `set_clock_groups` 偶因续行、命令参数或成员重叠而被跳过。旧版导出把剩余未知的时钟关系作为建议对象，可能写出与原分组意图相冲突的异步命令。

建议 SDC 现将被跳过的分组标为待审查，暂缓写出新的异步分组。CLI、HTML 报告和 Cocoa 的 SDC 导出使用同一套建议逻辑。已有分组均有效时，仍可为其他符合条件的时钟对生成建议。Strict CDC 策略沿用 249。

| 最小工程 | 基线导出的新分组 | 候选导出的新分组 | 两版的 CDC 路径数 |
|---|---:|---:|---:|
| 缺失续行、`-allow_paths -quiet`、无效选项、冲突的关系类型或成员重叠 | 各 1 | 各 0，标记待审查 | 各 2 |
| 无原分组 | 1 | 1 | 2 |
| 合法的 A/B 互斥分组，另有独立的 C | 2 | 2 | 1 |

真实对照沿用 Sipeed 提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16` 的 DVI TX 网表、`cam2dvi_tx` 封装及像素和串行时钟配置。原始整板工程的约束确有 [缺失续行](stage-sdc-clock-group-continuation.md)。DVI 子设计用独立约束副本复现相同的换行形式，使网表和时钟配置保持可比。基线仍建议把 `pixel` 和 `serial` 设为异步。候选保留六条待核验的内部路径，建议先复核原分组。

去掉整个分组声明的对照仍导出一条异步建议。补齐续行的互斥对照在两版的 Strict CDC 退出码均为 0。三组对照的诊断、时钟关系、CDC 结果和验收结论分别与基线一致。

复核原始整板 SDC 和公开网表组合时，两版都保留 243 条 CDC 路径并返回 Strict CDC 退出码 5。基线导出把 `clk`、`cmos_vsync` 和四路 `ddr_dqs` 的时钟族列为异步。候选保留各时钟声明的建议，并将这条异步分组建议改为复核提醒。

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 173 个用例及 2,544 条断言。CLI、JSON、HTML 和建议 SDC 的定向检查覆盖五类被跳过的分组、两种合法对照及 Cam2DVI 的 DVI 子设计。

完整 CTest 通过 1,043 项，用时 35.69 秒。只读挂载 DMG 后，包内 CLI 和 Cocoa 应用通过八组定向用例。Cam2DVI 子设计的桌面后台报表导出、200 时钟 JSON 对照和 800 时钟矩阵通过。CLI 与桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及 Cam2DVI 整板网表。排除运行和启动时间后，110 项的分析 JSON、诊断顺序及退出码均一致。109 个工程的建议 SDC 一致，Cam2DVI 整板的差异仅在建议文件的时钟分组段，已逐行复查。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `9f7e6c07ce171c345d65963ce0701d5c26823932bf1bba77cf3706353f345c39`。
