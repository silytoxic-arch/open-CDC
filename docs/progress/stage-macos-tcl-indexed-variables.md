# macOS Tcl 索引变量

以本地提交 `8144e00` 和 Strict CDC 策略 230 为基线。旧版把 `$policy(mode)` 的一部分当作标量 `$policy`，余下字符作为普通文本，还允许使用 `set` 给标量写入同名数组元素。两种情况都能触发错误的时钟互斥声明，使一条实际跨域路径消失并通过严格检查。

策略 231 在 Tcl 词语、命令脚本和表达式中识别完整的索引变量。索引支持变量、命令替换和转义，并可包含空格或方括号字符。变量作用域按数组名判定，索引中的 `::` 保留为键的一部分。已知标量与同名数组之间的类型冲突会报告原始变量名并中止该操作。未定义的索引变量报告完整元素名。[Tcl 语法参考](https://www.tcl-lang.org/man/tcl8.6/TclCmd/Tcl.htm)

## 定向对照

两个主时钟分别驱动 `top.launch` 和 `top.q`。测试约束以 Tcl 决定是否声明时钟互斥。本机 Tcl 8.5.9 对照记录了返回状态和互斥命令调用次数。

| 约束情形 | 基线退出码 / 跨域路径 | 新版退出码 / 跨域路径 |
|---|---:|---:|
| 通过索引读取已知标量 | 0 / 0 | 1 / 1 |
| 向已知标量写入同名数组元素 | 0 / 0 | 1 / 1 |
| 固定索引、嵌套动态索引、键中含空格及 `]` | 1 / 1 | 0 / 0 |
| 过程通过 `global` 读取含 `::` 的索引 | 1 / 1 | 0 / 0 |
| 在短路的分支中引用带命令替换的索引 | 5 / 1 | 0 / 0 |
| 原始 MiSTVGA 片段，显式提供 `quartus_sta` | 1 / 1 | 0 / 0 |
| 原始 MiSTVGA 片段，显式提供 `quartus_fit` | 1 / 1 | 5 / 1 |
| 原始 MiSTVGA 片段，缺少 TimeQuest 变量 | 1 / 1 | 1 / 1 |

两个类型冲突用例的 `top.launch → top.q` 重新出现在报告中，时钟关系为未知。`quartus_fit` 条件正常求值，测试工程保留未知时钟关系和一条需要复核的路径。缺少工具环境时，诊断指向 `::TimeQuestInfo(nameofexecutable)`。

## 原始 MiSTVGA 约束

从固定提交 `6de2899da398524183b22484d996498793a50589` 的原始 DDR SDC 提取流程判定片段，保持代码内容。STA 与 FIT 值由定向用例显式提供。使用同一提交的完整扩展工程、顶层 `a5gx_mistvga_top` 运行新旧 CLI，两版均有 329 条跨域路径、149 条诊断及退出码 1，完整时钟和 CDC 结果一致。31 条 DDR 诊断从数组名细化到实际元素，例如 `::TimeQuestInfo(nameofexecutable)` 和 `t(DH)`。辅助脚本缺失、厂商工具提供的数组及 `array` 子命令仍是完整工程的约束覆盖缺口。[MiSTVGA 原始 DDR 约束](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/ip/ssram/memory/synthesis/submodules/memory_mem_if_ddr3_emif_0_p0.sdc)

另用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 SV 和 VHDL 回归脚本的 109 个固定配置及 Cam2DVI 整板网表。排除运行时间和策略版本后，110 个配置的 CLI 退出码、完整 JSON、诊断顺序和建议 SDC 均一致。

## 本机回归

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。使用 arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 4
build/bin/opencdc_tests '[constraints]'
opencdc analyze scalar.ocdc.json --quiet --require-clean --json result.json --html result.html
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向约束回归通过 124 个用例及 1,764 条断言。完整 CTest 通过 1,024 项，用时 33.38 秒。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，包内 CLI、JSON、HTML 和 Cocoa 桌面应用通过十个定向用例，并通过 200 时钟 JSON 对照、800 时钟矩阵和后台报表导出测试。镜像完整性、应用 ad hoc 签名和 SHA-256 均通过校验。包内主程序均为 arm64，最低部署目标为 macOS 15.0。

DMG 的 SHA-256 为 `c4234851e1208a3617d9dd6ea1f60bb93a76fe9bc2fc1370e86bff2e9a0cdfc6`。
