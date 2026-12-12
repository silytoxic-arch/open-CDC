# 按生效的 setup 和 hold 检查应用输出例外

本阶段以本地提交 `16edd54` 为基线，构建版本为 OpenCDC 0.96.1。旧版对每条输出延迟同时要求 setup 和 hold 匹配例外。Vivado 用例只声明 `-max` 并以 `set_false_path -setup` 覆盖该连接，旧版仍返回 5。策略 **7** 使用替换和叠加之后的有效延迟，按输出位匹配实际声明的 setup 和 hold 检查。该用例现在通过。匹配规则同时用于有源时钟域的跨域输出和缺少源时钟域的输出连接。[AMD 输出延迟文档](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Min-and-Max-Output-Delay-Command-Options)

Quartus 中同一输出位及参考只有一种有效延迟时，保留由该值补齐的检查。分别声明 `-max` 和 `-min` 的情况独立匹配。Quartus 的单独 `-max` 用例在 setup 例外后仍报告 hold。跨位例外只影响其覆盖的位，测试还验证了已被替换的旧声明、已知时钟的异步输出和缺少源时钟时的边沿匹配。[Altera 命令参考](https://docs.altera.com/r/docs/683432/26.3/quartus-prime-pro-edition-user-guide-scripting/set_output_delay-quartus-sdc)

JSON 的 `unverifiedChecks` 列出仍需验证的检查项。HTML 和 Qt 显示相同内容，并保留输出端口及约束位置。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **837/837** 通过，包含 Quartus 默认 hold 的 Qt 明细验证。
- Quartus 的单独 `-min` 在切除 hold 后仍报告 setup。向两位总线的第一位加显式 `-min` 后，两位的 hold 条目分别指向各自生效的声明。
- MiSTVGA 固定提交 `6de2899da398524183b22484d996498793a50589`，原始 Arria V GX 工程 `a5gx_mistvga.qpf`，顶层 `a5gx_mistvga_top`。原始 SDC 第 37 行的 130 条连接标记为 setup，第 38 行的 130 条标记为 hold。把原工程导出为 OpenCDC 工程并额外加载 `set_false_path -setup -to [get_ports {fsm_a[0]}]` 后，基线仍报告 260 条，新版报告 258 条。减少的两条均属于该位和第 37 行，其余连接与 316 条已识别跨域路径一致。[上游 SDC](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/a5gx_mistvga.sdc)
- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**。时钟、CDC 路径、阻断项和通过状态一致，`CDC-UNDRIVEN` 均为 2,860 条。去除新增报告字段并统一策略版本后，5 个配置仅有诊断排序差异。
- 挂载 arm64 DMG，用原生 Qt 和 CLI 验证 8 个定向用例，复核 MiSTVGA、Cam2DVI 和 Template_MiSTer。DMG 和归档包中的定向 CLI 报告在去除运行时间字段后逐项一致。应用通过本地 ad hoc 签名检查，DMG 和归档包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/output-delay-checks-packages"
```
