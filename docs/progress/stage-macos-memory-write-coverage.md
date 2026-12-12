# macOS 多过程存储器写入覆盖

本阶段以提交 `b848f77` 为基线，将 Strict CDC 从策略 179 升级至 180。Verilog 非打包数组有多个时钟过程写入时，前端按每个过程产生的实际连续位段建立读依赖。互不重叠的位只引用写入它们的过程，重叠位保留所有潜在写入来源。读到没有写入来源的位时，报告仍指向原数组位置。过程内先执行的阻塞赋值继续提供本次读取的值。

## 复现

两个时钟分别写槽位 0、1，第三个时钟读取这两处以及从未写入的槽位 2。基线发出两条 `CDC-UNDRIVEN`，位置分别落在两个写入副本。候选保留三条跨域，分别是两条到读取寄存器的路径和槽位 1 到槽位 0 的移位路径。唯一悬空告警准确定位到第三个槽位起点 `slots{16}`。

另一个用例包含动态整字写入，以及另一时钟在固定字的低半字写入。低半字保留两个写域，高半字只依赖整字写域；写过程在完成低半字阻塞赋值后读取高半字，仍得到正确的整字写入来源。独立 IR 对照确认，同一过程在阻塞赋值后立即读取同一独占槽位时使用当前输入值。

## 原始工程

MiSTVGA 固定提交 `6de2899da398524183b22484d996498793a50589`，保留原始 Arria V GX QPF 和 SDC，顶层 `a5gx_mistvga_top`，器件 `5AGXFB3H4F35C4`。四个 Avalon 移位 FIFO 及 VGA 平面缓冲通过多个过程写入各自的槽位。候选去掉 20 条 FIFO 副本告警和 4 条 VGA 副本告警。全工程警告从 52 条降至 28 条。其余 21 条悬空依赖继续报告，包含 VHDL 上电状态、收发器管理端口以及 ROM 初始化覆盖。329 条跨域的标识、状态和判定一致，155 条路径的层级说明因中间依赖简化而更新。建议 SDC 一致，原工程仍由其他阻断项判为未通过。 [工程许可](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE) · [Avalon FIFO 源文件](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/ip/ssram/memory/synthesis/submodules/altera_avalon_sc_fifo.v#L284-L327) · [VGA 写入过程](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/rtl/vga.v#L1105-L1110) · [原始 SDC](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/a5gx_mistvga.sdc)

OV13850 使用同一份 MIG 仿真网表和 XDC，时钟分析、346 条跨域和 124 条警告与基线一致。 [输入与许可记录](stage-macos-xci-block-memory-width.md)

BrianHG-DDR3 固定在 `a2b1746fe97a9f1b77a3682afc05701437f8a9c7`。DECA 双层、Cyclone V 单层和 DECA 硬件寄存器三个图形配置分别新增 2、1 和 3 条 `CDC-003` 路径。依赖从命令域滚动位置或图形控制寄存器出发，经窗口读取器的 `CMD_vid_tile_x_begin` 连到视频域 `tile_x_pos`。原始行缓冲在视频时钟下加载该输入。 [窗口读取器](https://github.com/BrianHGinc/BrianHG-DDR3-Controller/blob/a2b1746fe97a9f1b77a3682afc05701437f8a9c7/BrianHG_DDR3_GFX_source_v16/BrianHG_GFX_Window_DDR3_Reader.sv#L247) · [视频域加载](https://github.com/BrianHGinc/BrianHG-DDR3-Controller/blob/a2b1746fe97a9f1b77a3682afc05701437f8a9c7/BrianHG_DDR3_GFX_source_v16/BrianHG_GFX_Video_Line_Buffer.sv#L434-L445)

按 `tools/ci/sv-corpus.sh` 和 `tools/ci/vhdl-corpus.sh` 列出的 109 个配置对照策略 179 和 180。14 个配置的报告有变化，`CDC-UNDRIVEN` 总数由 2,830 降至 2,007，其中 Taxi ADM_PCIE_9V3 减少 344 条，Genesis MiSTer 减少 269 条。全部原有跨域标识仍在，新增路径为上述 6 条。已有路径的变动涉及层级证据、报告编号、重汇聚引用及规则详情。Strict CDC 的通过或阻断结论、建议 SDC 在全部配置中一致。

分析保留了可能同时写入同一位的来源。存储器的实际写冲突优先级和协议时序仍需工程侧验证。

## 本地验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。OpenCDC 版本为 0.96.1，Release 构建启用警告即错误。专项 CTest 通过 178 项，完整 CTest 通过 996 项。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/memory-writes-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/memory-writes-packages"
opencdc analyze MiSTVGA/fpga/a5gx/a5gx_mistvga.qpf --require-clean --quiet --json mistvga.json --suggest-sdc mistvga.sdc
opencdc analyze ov13850-netlist.ocdc.json --require-clean --quiet --json ov13850.json --suggest-sdc ov13850.sdc
```

DMG 与 TGZ 均通过 arm64 架构、应用签名、系统 Tcl 链接及 SHA-256 校验。包内原生 Cocoa 应用验证了重叠写入和未写入槽位两种报告，并通过消息搜索、延迟列表与取消测试。两份包内 CLI 均通过完整 Strict CDC 回归。安装包采用本机 ad-hoc 签名。
