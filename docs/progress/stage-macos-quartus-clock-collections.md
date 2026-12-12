# Quartus 时钟集合的计数与遍历

基线为本地提交 `8f015f3`，版本 OpenCDC 0.96.1。旧版把 `[get_clocks -nowarn sv_reconfig_pma_testbus_clk_?]` 返回的占位选择器计为一个时钟，导致空集合分支被跳过。缩减用例的输入延迟现会应用，跳过的输入源由 1 降为 0，Strict CDC 退出码由 5 变为 0。[Quartus get_clocks](https://docs.altera.com/r/docs/683432/26.3/quartus-prime-pro-edition-user-guide-scripting/get_clocks-quartus-sdc)

Strict CDC 策略 19 在 Quartus 方言下为 Tcl 保存查询时可解析的已声明时钟成员。计数、遍历、集合合并后的查询和 `get_clock_info` 使用实际成员。支持通配符、正则表达式、忽略大小写及可追溯至已声明时钟的对象。循环可以新建时钟，已保存的集合成员保持稳定。循环返回的时钟对象按名称精确绑定，名称本身包含通配符时保留字面含义。需要建域后才可判定的筛选或派生时钟扩展，在作为 Tcl 值消费时会报告诊断。用于时序约束的选择器继续使用建域后的模型。

## macOS 验证

- Release 构建使用 macOS 15.3.1 ARM64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**863/863 项 CTest** 通过。用例覆盖空匹配、重叠查询、保存集合、循环内创建时钟、字面名称和延后求解的选择器。
- MiSTVGA 固定提交 `6de2899da398524183b22484d996498793a50589`，Arria V GX `5AGXFB3H4F35C4`，顶层 `a5gx_mistvga_top`。保留原始 Quartus 工程及原 Intel IP 约束。空集合分支现在执行，并报告第 42 行的 `reg_init[0]` 时钟引脚未匹配。候选增加一条 `CON-UNMATCHED`，警告由 52 项增为 53 项。841 个寄存器的归域和 316 条 CDC 路径与基线逐项一致，严格验收仍阻断。[MiSTVGA 原始约束](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/xcvr_reconfig/av_xcvr_reconfig.sdc#L40)
- SystemVerilog 和 VHDL 语料共 **109 个工程配置**。所有时钟模型、CDC 路径和 Strict CDC 通过状态与基线一致。MiSTVGA 增加上述诊断，另有五个配置只改变了诊断顺序。两版均报告 2,860 项 `CDC-UNDRIVEN`。
- ARM64 DMG 和 tar.gz 的 CLI 与本机构建逐字节一致，两种包通过 SHA-256 校验。DMG 应用通过本地签名验证。原生 Cocoa Qt 和包内 CLI 对四个集合用例给出一致的验收结果。包内 CLI 复测了原始 MiSTVGA 和 Cam2DVI 默认配置。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/clock-collections-packages"
```
