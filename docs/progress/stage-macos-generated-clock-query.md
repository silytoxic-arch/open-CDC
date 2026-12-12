# 展开派生时钟查询

本阶段以本地提交 `cfa6f7e` 为基线，构建 OpenCDC 0.96.1。旧版只有与 `-filter` 或 `-regexp` 一起使用时才处理 `-include_generated_clocks`。在 A → B → C 的时钟树中，普通查询只选中 A，导致 C 到 A 的路径例外被漏用并通过 Strict CDC。把同一查询作为 `set_output_delay` 的参考也会误用 A 并通过。

Strict CDC 策略 **11** 在时钟追踪和主时钟链接完成后解析查询。普通名称、对象查询及 Tcl 变量中的集合会包含命中的时钟及所有派生后代。以子时钟为起点时，选择范围限于该子树。分组、方向性路径例外和边沿限定例外共用展开结果。I/O 延迟的参考集合需要恰好一个时钟。时钟定义阶段的 `-master_clock` 仍要求可直接引用的名称。[AMD get_clocks](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/get_clocks)

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release CTest **847/847** 通过。A 到 B 到 C 的两级用例复核了 1 条 C 到 A 的异步寄存器跨域，限定 A 的用例通过。A 系列作为输出延迟参考时报告 3 个候选并阻断验收。测试还覆盖子树、兄弟时钟、叶时钟、边沿限定例外和重叠分组。
- Microwatt 固定提交 `f341bed306a9a7281bf65200df8cc1f0a002617d`，CC-BY 4.0。Arty A7-35 目标使用 `xc7a35ticsg324-1L`，顶层 `toplevel`。语料保留板级 XDC，JTAG 变体另有 `mw_jtag.sdc`。分组中的 4 项派生时钟关系现在直接引用包含它们的约束，**173 条 CDC 路径**逐项一致。把补充文件中的分组替换为 `sys_clk_pin` 系列到 TCK 的单向 false path 后，4 个派生时钟到 TCK 的关系由未知变为异步，其余方向逐项一致。[Microwatt 板级 XDC](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/fpga/arty_a7.xdc)
- SURF 固定提交 `f0b5e3a7b5ab191be1cb5f4453e418299181c9d8`，三条款 BSD 风格许可。161 MHz CAUI4 配置使用 `Caui4GtyIpWrapper` 和语料的 `surf_caui4_161.sdc`。通过 `-of_objects` 获取的 3 项派生时钟关系直接与分组关联，2 条 CDC 路径及验收判定逐项一致。[SURF 许可](https://github.com/slaclab/surf/blob/f0b5e3a7b5ab191be1cb5f4453e418299181c9d8/LICENSE.txt)

- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**。CDC、RTL、展开与 Strict CDC 判定逐项一致。13 个配置中的 51 项时钟关系只更新了分组来源的说明，4 个配置的诊断仅有排序差异。`CDC-UNDRIVEN` 均为 2,860 条。
- 只读挂载 arm64 DMG，验证 CLI 和原生 Qt 的四个定向用例。归档包和 DMG 内的 CLI 报告除运行时间外逐项一致。复核了 Microwatt、SURF、Cam2DVI 和 Template_MiSTer。应用通过本地 ad hoc 签名校验，两个安装包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/generated-clock-query-packages"
```
