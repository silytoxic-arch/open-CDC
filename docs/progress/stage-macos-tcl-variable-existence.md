# macOS Tcl 标量存在性与删除

以本地提交 `8237f15` 和 Strict CDC 策略 226 为基线。旧版把 `info exists` 和 `unset` 记为未支持，依赖这些命令的时钟约束无法完成判断。策略 227 在当前变量帧中查询标量是否存在。已赋空字符串的变量仍存在，未定义的局部变量返回 0。过程可以通过 `::` 限定名或 `global` 别名访问根变量。删除已经链接的变量时，删除根变量的值，之后的赋值仍通过同一别名。[Tcl info](https://www.tcl-lang.org/man/tcl8.6/TclCmd/info.htm#M28) · [Tcl global](https://www.tcl-lang.org/man/tcl8.6/TclCmd/global.htm)

标量 `unset` 支持 `-nocomplain` 和 `--`。失败的变量读取、表达式和增量操作不会创建可供存在性查询的空值。列表追加在展开参数之后访问变量。定向测试覆盖 `lappend` 的参数替换先删除原变量，再写入新的列表。数组和未建模的 Tcl 运行时预置变量继续产生未解析状态，依赖它们的分支暂缓应用。

## 缩减工程

两个主时钟分别驱动发射和捕获寄存器。受 Tcl 条件控制的互斥声明决定跨域是否参与验收。在 macOS 自带 Tcl 8.5.9 中独立核对了作用域、显式空值、全局链接、删除和失败赋值。

| 条件控制的约束 | 基线退出码 / 时钟关系 / 路径数 | 新版退出码 / 时钟关系 / 路径数 |
|---|---|---|
| 过程查询显式赋空值的全局变量 | 5 / 未知 / 1 | 0 / 互斥 / 0 |
| 通过全局别名删除后查询变量 | 5 / 未知 / 1 | 0 / 互斥 / 0 |
| 查询工具的环境数组元素 | 5 / 未知 / 1 | 5 / 未知 / 1 |
| `info exists` 缺少变量名 | 5 / 未知 / 1 | 1 / 未知 / 1 |

环境查询和错误实参用例均保留 `top.launch → top.q`。HTML 和 JSON 分别记录未解析 Tcl 或分析错误。

## 原始 MiSTVGA DDR 约束

沿用固定提交 `6de2899da398524183b22484d996498793a50589` 的 Arria V GX 工程和上一阶段的导出副本，保持顶层 `a5gx_mistvga_top` 及原始 DDR SDC。第 146 行的缓存条件现在进入初始化分支，暴露第 148 行的原始初始化过程缺失。第 160 行的标量查询也已执行。未解析 Tcl 计数由 182 降至 170，缺失辅助脚本仍为 3 个。失败赋值不再创建空值后，后续缺失变量增加了 244 项分析错误。两版的建域和完整 CDC 数据逐项一致，均报告 329 条路径，严格检查仍返回 1。[MiSTVGA 原始约束](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/ip/ssram/memory/synthesis/submodules/memory_mem_if_ddr3_emif_0_p0.sdc)

## 固定 HDL 语料

对照仓库现有 SV 和 VHDL 回归脚本的 109 个本地锁定配置及 Cam2DVI 整板网表。两版运行相同工程和目标的 `analyze --quiet --require-clean --json … --suggest-sdc …`。排除运行时间和策略版本后，110 个配置的 CLI 退出码、完整 JSON、诊断顺序和建议 SDC 均一致。

## 本机回归

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 4
build/bin/opencdc_tests '[constraints]'
opencdc analyze defined.ocdc.json --require-clean --quiet --json result.json --html result.html
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

约束定向回归通过 118 个用例和 1,735 条断言。完整 CTest 通过 1,018 项。DMG 通过镜像完整性、应用签名和 SHA-256 校验，CLI 和桌面主程序均为 arm64，最低部署目标为 macOS 15.0。

只读挂载 DMG 后，包内 CLI、JSON、HTML 和 Cocoa 界面复核了四个缩减用例。包内还通过 800 时钟矩阵及后台报表导出测试。

DMG 的 SHA-256 为 `3df5e4b1bb432eaebb7d06f5a154b493c91e3cd8d5055f1a1d4ec3379bd32ef2`。
