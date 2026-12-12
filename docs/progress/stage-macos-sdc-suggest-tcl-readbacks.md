# macOS 建议 SDC 与 Tcl 已读时钟属性

基线为本地提交 `b53ebb8`。Tcl 已读取的时钟属性可能依赖尚未声明的输入。MMCM 复现中，Tcl 从模型读取 4 ns 的输出周期并建立一条假路径。旧版建议为主时钟填入 10 ns 占位周期，回读将输出周期改为 5 ns，并在延后求值后丢失原有假路径。SURF GTP7 的主时钟名称读取也会受接收时钟改名影响。

导出前对比 Tcl 已记录的属性和候选声明可提供的属性。对于周期、波形及占空比，沿生成主时钟和寄存器捕获关系追溯已读值的依赖。直接属性的数值比较与 Tcl 重读检查采用同一容差。如果候选名称或占位周期可能改变已读属性，时钟声明进入人工复核。能保留观察值的独立建议仍可导出。Strict CDC 策略沿用 249。

## 回读对照

| 已有 Tcl 读数 | 候选回读结果 |
|---|---|
| MMCM 输入周期由配置提供，Tcl 读取 4 ns 输出 | 输入周期继续待确认，输出仍为 4 ns，原有假路径保留 |
| 用户已明确声明 8 ns MMCM 输入 | 输出仍为 4 ns，原有假路径保留，独立输入仍可建议 |
| SURF GTP7 的 `MASTER_CLOCK` 筛选 | 保留原有互斥分组和 13 条 CDC 路径 |
| SURF GTP7 的 `NAME` 读取 | 保留 Tcl 使用的时钟名称、分组和 13 条 CDC 路径 |
| SURF GTP7 已读出接收时钟周期 2.56 ns | 时钟建议读回同一周期，原有 Tcl 分组继续生效 |

SURF GTP7 使用固定提交 `f0b5e3a7b5ab191be1cb5f4453e418299181c9d8`、顶层 `Pgp3Gtp7IpWrapper`、`xc7a200t` 速率等级 `-2`、原有 RTL 和 6G 收发器 XCI。在独立 SDC 副本中，Tcl 读取 `U_RX_PLL/CLKOUT1` 的 `MASTER_CLOCK`，通过时为 `stable` 与 `axil` 建立物理互斥分组。旧版建议回读后的名称变更使该分组失效，跨域路径由 13 条增至 43 条并出现 Tcl 已读属性失效诊断。修复后保留 13 条路径和原有分组。 [SURF 固定工程配置](stage-macos-sdc-suggest-clock-periods.md) · [上游许可证](https://github.com/slaclab/surf/blob/f0b5e3a7b5ab191be1cb5f4453e418299181c9d8/LICENSE.txt)

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 194 个用例及 3,486 条断言。

完整 CTest 通过 1,064 项，用时 36.28 秒。只读挂载 DMG 后，包内 CLI、Cocoa、HTML 和 SDC 回读通过五组对照。200 时钟 JSON、800 时钟矩阵与桌面后台导出通过。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `0642f466f381ad800ee37e453969c399aabbda26fd64bee1bebf12adf9fff2ec`。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及 Cam2DVI 整板。排除启动和运行时间后，110 项的分析 JSON、诊断顺序、退出码和建议 SDC 均与基线一致。Cam2DVI 整板包含 243 条 CDC 路径。
