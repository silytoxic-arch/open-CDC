# macOS Tcl 参数展开

以本地提交 `1818d9f` 和 Strict CDC 策略 235 为基线。旧版把 Tcl 的 `{*}$args` 拆成字面星号和另一个参数，向过程传入错误的首参或参数数量。两个定向用例因此错误声明了时钟互斥，隐藏了实际跨域路径并通过了严格检查。

策略 236 识别参数展开前缀，先求值，再按 Tcl 列表边界将元素作为单独参数传入命令。已展开的元素保留字面内容。由 `list`、`lappend` 和过程可变参数建立的已知边界可以携带时钟对象及延期求值元数据。非法列表会中止当前脚本，缺少可验证元素边界的工具集合保持待核验。PCIe IP 配置读取仍以字面声明作为可验证输入。[Tcl 参数展开规则](https://www.tcl-lang.org/man/tcl8.6/TclCmd/Tcl.htm)

## 定向对照

使用本机 Tcl 8.5.9 对照参数边界、控制流和实际互斥调用次数。缩减设计包含 `top.launch → top.q` 的潜在跨域路径。

| 约束情形 | 基线退出码 / 跨域路径 | 新版退出码 / 跨域路径 |
|---|---:|---:|
| 空展开改变过程参数数量、星号误作过程首参 | 0 / 0 | 5 / 1 |
| 展开 `set_clock_groups` 的选项 | 1 / 1 | 0 / 0 |
| 第一词展开为命令及参数 | 5 / 1 | 0 / 0 |
| 嵌套引号内含 `]`、展开元素保持字面内容 | 1 / 1 | 0 / 0 |
| 独立 `{*}` 后接续行 | 0 / 0 | 0 / 0 |
| NEORV32 原始转发语句，提供两项已知输入 | 5 / 1 | 0 / 0 |
| 带显式元素边界的时钟对象集合 | 1 / 1 | 0 / 0 |
| 原始时钟集合的展开边界待核验 | 1 / 1 | 5 / 1 |
| 无效列表后的互斥声明 | 1 / 0 | 1 / 1 |
| 未建模的选项提供过程 | 5 / 1 | 5 / 1 |
| 命令首词为空展开 | 5 / 0 | 0 / 0 |

两个旧版误放行用例恢复了未知关系的跨域路径。无效列表用例也恢复同一路径，并保留原始列表错误。额外对照使用三个递增计数表达式，确认普通参数和展开参数按从左到右的顺序求值。

## 原始工程输入

NEORV32 固定提交 `6536b6f43b8372654fff56bc448852bb8f128094` 的 Vivado 配置脚本使用 `set_param_properties {*}$param`。验证用例保留原始转发语句，以独立测试过程核对带空格参数的边界。[NEORV32 原始 Tcl 脚本](https://github.com/stnolting/neorv32/blob/6536b6f43b8372654fff56bc448852bb8f128094/rtl/system_integration/neorv32_vivado_ip.tcl#L115)

完整 MiSTVGA DDR 扩展工程使用固定提交 `6de2899da398524183b22484d996498793a50589` 和顶层 `a5gx_mistvga_top`。排除运行时间和策略版本，两版报告一致，共 329 条跨域路径、149 条诊断及 CLI 退出码 1。[MiSTVGA 原始 DDR 约束](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/ip/ssram/memory/synthesis/submodules/memory_mem_if_ddr3_emif_0_p0.sdc)

另用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 SV 和 VHDL 回归脚本的 109 个固定配置及 Cam2DVI 整板网表。排除运行时间和策略版本后，110 个配置的 CLI 退出码、完整 JSON、诊断顺序和建议 SDC 均一致。

## 本机回归

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。使用 arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 4
build/bin/opencdc_tests '[constraints]'
opencdc analyze native-site.ocdc.json --quiet --require-clean --json result.json --html result.html
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向约束回归通过 134 个用例及 1,812 条断言。完整 CTest 通过 1,034 项，用时 33.50 秒。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，包内 CLI、JSON、HTML 和 Cocoa 桌面应用通过十四个定向用例，并通过 200 时钟 JSON 对照、800 时钟矩阵和后台报表导出测试。镜像完整性、应用 ad hoc 签名和 SHA-256 均通过校验。包内主程序均为 arm64，最低部署目标为 macOS 15.0。

DMG 的 SHA-256 为 `f5e3e286383dbdcfcf187cfef4f2f9714875a5e9d71b3ee42d9475c80f70f4f4`。
