# macOS 建议 SDC 的时钟筛选回读

基线为本地提交 `367155e`。已有 `get_clocks -of_objects [get_ports b] -filter {PERIOD < 12}` 在 `b` 周期未知时返回待确认的成员。旧版建议回读时用 10 ns 占位周期让 `b` 通过筛选，已有 `set_clock_groups` 随即改变了跨域路径的时钟关系。`NAME`、`IS_USER_GENERATED` 和生成时钟展开也可因建议声明改变成员。

分析器保存已使用的时钟筛选结果。建议导出时，同时核对已接受的建议和当前候选对时钟名称、生成属性及主时钟名称的影响。周期筛选沿生成主时钟和寄存器捕获时钟追溯。新增占位周期可能影响筛选，或 `-include_generated_clocks` 因新增声明改变成员时，相关建议转为人工复核。独立的时钟建议仍可导出。Strict CDC 策略沿用 249。

## SDC 回读对照

| 条件 | 候选回读结果 |
|---|---|
| 输入或生成时钟的 `PERIOD` 未知 | 保留待确认的筛选成员和原有跨域关系 |
| 输入总线位 `b[1]` 建议改名为 `b_1` | 保留 `NAME` 筛选原先包含或排除该时钟的结果 |
| `IS_USER_GENERATED` 区分推断分频与已有生成声明 | 保留筛选结果，分频建议进入复核 |
| `MASTER_CLOCK` 或 `NAME` 与 `MASTER_CLOCK` 的组合 | 保留原有成员，防止两条分别可接受的建议共同改变结果 |
| `-include_generated_clocks`，带或不带筛选 | 保留展开成员，避免新增分频声明改变已有分组 |
| 用户已明确给出周期 | 保留有效的筛选和时钟分组 |

直接写在 Tcl `if` 中的待解析周期条件用于独立对照。该条件在两版的追加回读中都保留待确认状态。使用周期筛选的输出延迟、假路径及最小和最大时延也保留待确认的周期，独立输入仍可导出。

SURF GTP7 使用固定提交 `f0b5e3a7b5ab191be1cb5f4453e418299181c9d8`、顶层 `Pgp3Gtp7IpWrapper`、`xc7a200t` 速率等级 `-2` 和 6G 收发器 XCI。在独立 XDC 中保留 `axil` 与 `txPll` 声明、让 `stableClk` 周期待确认，并使用 `PERIOD < 12` 筛选 `stableClk` 的分组。旧版回读把 30 条关系未知的路径改判为异步。修复后保留 `CON-GROUP-UNRESOLVED` 和 43 条 CDC 路径的原有分类，其中 7 条异步，36 条关系未知。恢复原来的 6.4 ns 声明后，筛选正常生效，独立的收发器时钟仍可建议。 [SURF 固定工程配置](stage-macos-sdc-suggest-clock-periods.md) · [上游许可证](https://github.com/slaclab/surf/blob/f0b5e3a7b5ab191be1cb5f4453e418299181c9d8/LICENSE.txt)

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 192 个用例及 3,447 条断言。

完整 CTest 通过 1,062 项，用时 45.78 秒。只读挂载 DMG 后，包内 CLI、Cocoa、HTML 和 SDC 回读通过 12 组对照。200 时钟 JSON、800 时钟矩阵与桌面后台导出通过。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `1912217e48295fba64b8c1acb5f7ea195d7c6facd2814c60409423bdfa8a3882`。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及 Cam2DVI 整板。排除启动和运行时间后，110 项分析 JSON、诊断顺序、退出码和建议 SDC 均与基线一致。Cam2DVI 整板包含 243 条 CDC 路径。
