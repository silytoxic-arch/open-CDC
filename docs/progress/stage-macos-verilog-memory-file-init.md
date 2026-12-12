# macOS Verilog 存储器文件初始化

本阶段以提交 `2482c1b` 为基线，将 Strict CDC 从策略 180 升级至 181。前端读取静态 `initial` 块中的 `$readmemh` 和 `$readmemb` 文件，支持带注释的数据、地址标记、有方向的读入区间以及二进制和十六进制的四态数据。相对路径依次从工程目录、调用所在的源文件目录和工程包含目录解析。打开的初始化文件也参与报告输出路径保护。 [IEEE 1364-2005 §17.2.9](https://www.eg.bucknell.edu/~csci320/2016-fall/wp-content/uploads/2015/08/verilog-std-1364-2005.pdf#page=326)

已填充的只读位成为具有已知或显式四态值的驱动。实际存在运行时写入的位保留寄存器和写入时钟域。加载不完整、使用运行时文件名、地址超界或文件无法读取时，报告保留未核验状态。格式错误时，文件中前缀数据也留待核验。

## 复现与原始工程

两字节 ROM 通过参数传入文件名并按动态地址读取。基线输出 `CDC-UNDRIVEN` 并阻断验收。候选在 IR 中按声明地址顺序保存 `0A` 和 `D2`，通过严格验收。CLI 回归同时覆盖缺失文件、越界地址、保留 X/Z 的稀疏二进制文件、报告目标与数据文件冲突以及可写 RAM。

MiSTVGA 固定提交 `6de2899da398524183b22484d996498793a50589`，顶层 `a5gx_mistvga_top`，器件 `5AGXFB3H4F35C4`，使用原始 QPF 和 SDC。PCI 桥的 `ROM_FILE` 选择包含 8,192 个 32 位字的 `boot1.hex`。原工程目录和桥模块所在目录的文件字节一致，SHA-256 为 `64cb26b761e0334cbeaeed3caa56763448d37b6df414ce2045ba32cc7aec439e`。候选消除了 `rom_mem{0}` 的悬空告警，原工程警告从 28 条降至 27 条，329 条跨域路径逐项相同，建议 SDC 一致。原工程仍受其他 Strict CDC 项阻断。 [工程许可](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE) · [PCI 桥加载语句](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/rtl/pci_vga_bridge.sv#L120-L123) · [原始 ROM 文件](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/boot1.hex) · [原始 SDC](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/a5gx_mistvga.sdc)

OV13850 使用同一份 MIG 仿真网表和 XDC，时钟分析、346 条跨域和 124 条警告与基线一致。 [输入与许可记录](stage-macos-xci-block-memory-width.md)

按 `tools/ci/sv-corpus.sh` 和 `tools/ci/vhdl-corpus.sh` 对照 109 个本地配置。MiSTVGA、Genesis MiSTer、C64 MiSTer 和 ULX3S ZX Spectrum 合计消除 6 条悬空依赖告警，`CDC-UNDRIVEN` 总数由 2,007 降为 2,001。新增 16 条镜像诊断，分别涉及 14 次文件无法读取和 2 次连续镜像数据不足。所有配置的 CDC 路径、建议 SDC 和严格验收结论一致。

## 本地验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。OpenCDC 版本为 0.96.1，Release 构建启用警告即错误。专项 CTest 通过 150 项，完整 CTest 通过 996 项。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/rom-file-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/rom-file-packages"
opencdc analyze MiSTVGA/fpga/a5gx/a5gx_mistvga.qpf --require-clean --quiet --json mistvga.json --suggest-sdc mistvga.sdc
opencdc analyze ov13850-netlist.ocdc.json --require-clean --quiet --json ov13850.json --suggest-sdc ov13850.sdc
```

DMG 与 TGZ 均通过 arm64 架构、应用签名、系统 Tcl 链接及 SHA-256 校验。包内原生 Cocoa 应用通过完整 ROM 的严格验收并正确报告稀疏 ROM 的未写入地址。消息搜索、延迟列表、取消和完整命令行验收均通过。安装包使用本机 ad-hoc 签名。
