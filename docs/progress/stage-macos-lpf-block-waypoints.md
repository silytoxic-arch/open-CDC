# macOS Lattice LPF 网络和引脚路径例外

基线为本地提交 `37d9d4e`。过去 LPF 导入把 `BLOCK NET` 和 `BLOCK COMP … PIN …` 归入忽略提示。Lattice Diamond 定义这两种偏好分别作用于经过指定网络或器件引脚的路径，并要求定向 `BLOCK PATH` 的时钟端点与时钟端点配对。 [Lattice Diamond 约束参考](https://manualzz.com/doc/o/nfpgm/lattice-3.4-help-diamond-help-constraints-reference-guide) · [Lattice 时钟路径方向说明](https://www.latticesemi.com/support/answerdatabase/1/9/6/1964)

macOS LPF 导入把网络模式或指定引脚交给现有的 SDC `set_false_path -through` 匹配。只有已验证经过指定对象的路径取得例外证据。CDC 报告继续评估该路径的结构风险，未匹配的对象提示人工核验。定向路径混用时钟和非时钟端点，或把网络当作定向端点时，导入会在原始 LPF 行报告 `CON-LPF-PARSE` 并触发建议 SDC 的复核提示。`BLOCK BUS` 仍出现在 `CON-LPF-IGNORED` 汇总中。Strict CDC 策略为 256。

## 原工程与对照

ZX Spectrum 使用固定提交 `19f242c057e25b38254004b1ea57306a28d85414`、顶层 `spectrum`、ULX3S 默认配置 ECP5 85k 和 CABGA381，以及 Makefile 的原始 Verilog 文件列表和 `ulx3s_v20.lpf`。该提交的文件树中没有顶层许可证，组件版权以原文件标注为准。 [固定工程来源](https://github.com/lawrie/ulx3s_zx_spectrum/tree/19f242c057e25b38254004b1ea57306a28d85414)

| 对照 | 基线 | 修复后 |
|---|---|---|
| 原版 LPF | 40 ns 主时钟，一条 PLL 锁定信号到 USB 状态寄存器的异步路径 | 同一条路径及其潜在风险保留 |
| LPF 副本追加 `BLOCK NET "dvi_clock_locked";` | 忽略网络例外 | 原路径记录第 459 行的网络例外，继续报告潜在风险 |
| LPF 副本追加 `BLOCK COMP "clk_dvi_usb_inst/pll_i" PIN "LOCK";` | 忽略引脚例外 | 原路径记录第 459 行的引脚例外，继续报告潜在风险 |
| 共享源寄存器的三条路径 | 三条路径关系均未知 | 网络通配或数据引脚各只覆盖指定一路，直连和带旁路的汇合路径保留为未知 |
| 定向路径使用 `FROM CLKNET` 和 `TO CELL` | 对指定目标错误声明异步例外 | 报告第 3 行无效，三条跨域关系均保留为未知 |

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
build/bin/opencdc_tests '[lpf],[diamond],[constraints],[sdc-suggest],[clock],[cdc]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 272 个用例及 4,979 条断言。

完整 CTest 通过 1,072 项，用时 33.67 秒。只读挂载 DMG 后，包内 CLI 复核 ULX3S 原工程、网络和引脚副本、直连与汇合旁路，以及无效约束的报告和建议 SDC。Cocoa 后台导出、200 时钟 JSON 和 800 时钟矩阵通过。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名及 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `0dba7760082365cd33a0d76eaf2d15a0cf117963d2096137a8cfd16a9b5f425d`。

使用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置和 Cam2DVI 整板。首次运行在写入大型 JSON 时遇到磁盘空间不足，保留已核验的 75 项并在临时内存盘上完成其余 35 项。归一化启动时间、运行时间及策略版本 255 到 256 后，110 项的 JSON、诊断顺序、退出码和建议 SDC 均与基线一致。ZX Spectrum、Liron 和 Cam2DVI 整板分别保留 1、17 和 243 条跨域路径。
