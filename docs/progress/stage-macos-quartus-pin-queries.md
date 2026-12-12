# Quartus 引脚名称的变量回查

基线为本地提交 `af79e5a`，软件版本为 OpenCDC 0.96.1。MiSTVGA 的 Intel IP 约束先用 `get_pins -compatibility_mode -no_duplicates` 查找 `reg_init[0]` 的时钟引脚，再把返回名称放进变量，作为下一次 `get_pins` 的参数。旧版根据展开前的字面模式判断是否走 Quartus 解析路径，回查中的两个选项被误报为未知。含相同层次结构的缩减工程在基线跳过一项输入约束，Strict CDC 退出码为 5。[MiSTVGA 原始约束](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/xcvr_reconfig/av_xcvr_reconfig.sdc#L42)

Strict CDC 策略 21 让引脚命令解析一次参数，再根据展开后的名称和选项使用相应的解析方式。重复的 Quartus 引脚名只返回一次。对于 `-nowarn` 查询，未匹配模式继续返回空集合。修复后缩减工程应用输入延迟，未归域而跳过的输入源从 1 个降为 0 个，Strict CDC 退出码为 0。[Quartus get_pins 手册](https://docs.altera.com/r/docs/683432/26.1/quartus-prime-pro-edition-user-guide/get_pins-quartus-sdc)

`get_pins` 同时收到名称模式和 `-of_objects` 时报告 `CON-PARSE`，使无效查询在严格验收中可见。[Vivado get_pins 手册](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/get_pins)

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**866/866 项 CTest** 通过。用例覆盖从集合读取引脚名、变量回查、重复匹配、选项缩写、静默的无匹配查询以及无效的模式和对象混用。
- 完整 MiSTVGA 使用提交 `6de2899da398524183b22484d996498793a50589`，Arria V GX `5AGXFB3H4F35C4`，顶层 `a5gx_mistvga_top`。内置重配置控制器模型仅暴露其外部接口，原始约束第 42 行的内部寄存器时钟引脚仍未匹配。841 个寄存器的归域、316 条 CDC 路径、诊断集合以及 Strict CDC 退出码 3 与基线一致。
- 比较了 SystemVerilog 和 VHDL 语料中的 **109 个工程配置**。时钟模型、CDC 路径和严格验收结论全部与基线一致。6 个配置仅改变诊断顺序，两版均报告 2,860 项 `CDC-UNDRIVEN`。
- DMG 和 tar.gz 的 CLI 与 Release 构建逐字节一致。两份归档均通过 SHA-256 校验，DMG 中的应用通过本地临时签名验证。包内 CLI 和原生 Cocoa 应用对引脚查询与正则的四个正反用例都给出一致的严格验收结果。Cam2DVI 默认 60 Hz 配置的建域、CDC 和验收结果与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/quartus-pin-queries-packages"
```
