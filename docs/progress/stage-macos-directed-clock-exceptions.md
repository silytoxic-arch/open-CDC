# 按路径方向应用时钟级例外

本阶段以本地提交 `d4c59f1` 为基线，构建 OpenCDC 0.96.1。最小工程在同源时钟 A 和 B 之间添加双向寄存器依赖，并在两个输出上使用相反的参考时钟。只声明 `set_false_path -from [get_clocks A] -to [get_clocks B]` 时，旧版把两个方向都判为异步，报告 2 条寄存器跨域和 2 条输出跨域。Strict CDC 策略 **10** 只报告 A 到 B 的 1 条寄存器跨域和 1 条输出跨域，B 到 A 保留同源关系。独立时钟之间的反向关系保持未知，并触发 `unknown-clock-crossings`。

全时钟路径的 `set_false_path` 与 `set_max_delay -datapath_only` 分别按起点和终点匹配。两个方向都声明时可以各自追溯到对应行。时钟组仍覆盖两个方向并优先于路径例外。CLI 按方向输出不同的时钟关系或原因，Qt 和 HTML 的矩阵行代表发射、列代表捕获。JSON 沿用每对时钟一项的结构，`relation` 和 `reason` 描述 `a` 到 `b`，反向有差异时附加 `reverseRelation` 和 `reverseReason`。同源关系和例外由静态建模确定，设计时序仍由 STA 检查。[AMD CDC 约束](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/About-CDC-Constraints) · [AMD 时钟分组](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/About-Clock-Groups)

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release CTest **840/840** 通过。定向用例覆盖前向 false path、反向 datapath-only、两个方向分别约束及时钟组优先级。
- Loongson Chiplab 固定提交 `810be643c83a47c26c7f06de2c3be652c9f44f73`，Mulan PSL v2。原板使用 Artix-7 `xc7a200tfbg676-2`，顶层 `soc_top`。第 197 行把 DDR 用户时钟到 33 MHz PLL 输出的路径切除，反向仍为同步。两版均报告 **138 条**寄存器跨域。同一文件中有两个方向约束的时钟对显示各自的约束位置。[Chiplab XDC](https://github.com/loongson-community/chiplab/blob/810be643c83a47c26c7f06de2c3be652c9f44f73/fpga/loongson/soc_up.xdc#L197)
- f32c 固定提交 `546d817ee66a58dd282c44c8cc845b608b9b111c`，BSD-2-Clause。ULX3S 的 Diamond 工程使用 `LFE5U-12F-8BG381C`，顶层 `top_sdram_dv`。两组双向 `BLOCK PATH` 各自显示四条原始 LPF 行，两版均报告 **15 条**寄存器跨域。[f32c LPF](https://github.com/f32c/f32c/blob/546d817ee66a58dd282c44c8cc845b608b9b111c/rtl/proj/lattice/constraints/ulx3s_fer.lpf#L280)

- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**。CDC 结果、RTL、展开数据和归一化 Strict CDC 判定逐项一致。6 个配置的时钟对报告补充了方向信息，6 个配置的诊断只有排序差异。`CDC-UNDRIVEN` 均为 2,860 条。
- 从只读挂载的 DMG 运行 arm64 CLI 和原生 Qt 桌面程序。4 个定向用例的 CLI 结果与归档包一致，比较时忽略运行时间字段。Template_MiSTer 仍报告覆盖缺口，Cam2DVI 的时钟和 CDC 结果与基线一致。应用通过本地 ad hoc 签名校验，两个包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/directed-clock-exceptions-packages"
```
