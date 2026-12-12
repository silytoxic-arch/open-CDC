# 建议约束的时钟名称及作用范围

本阶段以本地提交 `d2c81e8` 为基线，构建 OpenCDC 0.96.1。旧版把 `clk_x` 和 `clk__x` 转成同一个建议名称；回读时后一条定义替换前一条。已有名称 `data?` 用于建议分组时也会匹配 `data1`。时钟命名和查询行为参考 Vivado Tcl 命令文档。[create_clock](https://docs.amd.com/r/2022.1-English/ug835-vivado-tcl-commands/create_clock) · [get_clocks](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/get_clocks)

导出器会预留模型中的已有名称和别名。建议名冲突时增加数字后缀，时钟定义和分组引用使用同一名称。需要字面匹配标点、空格或总线下标时，使用锚定正则。输入时钟使用声明的端口名生成选择器。一个名称同时指向不同的时钟族时，相应方向继续列为待人工检查，其余可唯一选择的时钟族仍可分组。测试以 OpenCDC 约束回读为依据，并用本机 Tcl 检查字面正则，实际 STA 约束覆盖以目标工具为准。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release CTest **845/845** 通过。定向用例覆盖名称与数字后缀冲突、既有虚拟时钟、跨时钟族共享别名、带通配符和空格的已有时钟名，以及转义输入端口。
- Loongson Chiplab 固定提交 `810be643c83a47c26c7f06de2c3be652c9f44f73`，Mulan PSL v2，Artix-7 `xc7a200tfbg676-2`，顶层 `soc_top`。在临时副本中将两个 MAC 时钟改名为 `lan?a`、`lan1a`，同步修改原始 XDC 的引用。旧建议回读时两个查询的选择范围重叠，并报告 `CON-GROUP-OVERLAP`。新建议回读后只改变这两个时钟间的关系，保留 **138 条寄存器跨域**。[Chiplab XDC](https://github.com/loongson-community/chiplab/blob/810be643c83a47c26c7f06de2c3be652c9f44f73/fpga/loongson/soc_up.xdc)
- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**，并检查有时钟模型的配置所导出的时钟定义。建议名之间无重复，且与已声明时钟无冲突。时钟、CDC、展开和 Strict CDC 判定与基线逐项一致。4 个配置的诊断仅有排序差异。另验证两位输入时钟总线的每个位分别回读到原寄存器。
- 从只读挂载的 arm64 DMG 复测 Chiplab 临时副本。DMG 与归档包中的 CLI 导出三组相同的 SDC，转义输入端口回读后各时钟仍驱动一个寄存器。原生 Qt 的导出冒烟测试、Template_MiSTer 与 Cam2DVI 回归通过。应用通过本地 ad hoc 签名校验，两个安装包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/clock-identity-packages"
```
