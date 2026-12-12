# macOS SDC 正则匹配

基线为本地提交 `b95538b`，软件版本为 OpenCDC 0.96.1。Quartus 约束可在 `if` 中调用 Tcl `regexp`，并用捕获的层次前缀构造后续查询。旧版跳过匹配分支。复用 MiSTVGA 原始匹配表达式的缩减用例现在应用输入延迟，未归域而跳过的输入源从 1 个降为 0 个，Strict CDC 退出码由 5 变为 0。[MiSTVGA 原始约束](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/xcvr_reconfig/av_xcvr_reconfig.sdc#L45)

Strict CDC 策略 20 在 macOS 使用系统 Tcl 框架执行 `regexp`。OpenCDC 读取约束脚本并完成词替换，再将参数作为字面值传给固定的 `regexp` 命令。匹配成功后，捕获值写回当前 OpenCDC Tcl 作用域。无匹配时保留现有变量。无效正则表达式产生带文件位置的 `CON-PARSE` 错误并阻断严格验收。[Tcl regexp 手册](https://www.tcl-lang.org/man/tcl8.7/TclCmd/regexp.html)

## macOS 验证

- Release 构建使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3 和系统 Tcl 8.5.9。**865/865 项 CTest** 通过。用例覆盖前瞻和捕获、同位置最长匹配、不区分大小写、起始位置、内联索引、无匹配时变量保持原值、字面参数和无效模式。
- MiSTVGA 固定提交 `6de2899da398524183b22484d996498793a50589`，Arria V GX `5AGXFB3H4F35C4`，顶层 `a5gx_mistvga_top`。保留原始工程和 Intel IP 约束。第 42 行内部引脚 `reg_init[0]` 在当前模型中仍未匹配，原工程在到达正则分支之前就缺少输入。841 个寄存器的归域、316 条 CDC 路径、全部诊断和 Strict CDC 退出码 3 与基线一致。
- SystemVerilog 和 VHDL 共比较 **109 个工程配置**。时钟模型、CDC 路径和 Strict CDC 结论与基线一致。5 个配置仅改变诊断顺序，两版均报告 2,860 项 `CDC-UNDRIVEN`。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验，包内 CLI 与 Release 构建逐字节一致。DMG 应用通过本地临时签名核验，包内 CLI 和 Cocoa Qt 的正则用例验收结果一致。CLI 和应用均链接系统 Tcl。包内 CLI 复测了原始 MiSTVGA 及 Cam2DVI 默认 60 Hz 配置，Cam2DVI 与基线结果一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/regexp-packages"
```
