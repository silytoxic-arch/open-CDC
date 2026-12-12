# macOS VHDL 整数比较

本阶段以提交 `f5feee3` 为基线，将 Strict CDC 从策略 178 升级至 179。VHDL 预定义整数比较使用转换为基类型前的操作数范围。仅当两个范围中所有合法取值的比较结果相同时，才把结果折叠为常量。比较仍可有两种结果时，原有数据依赖继续参与分析。用户定义的运算符和带显式非二值位的运算数沿用原有处理。 [IEEE 1076 标量类型与范围](https://www.govinfo.gov/content/pkg/GOVPUB-C13-450de7e40caae4fa4516ee8430eeb805/pdf/GOVPUB-C13-450de7e40caae4fa4516ee8430eeb805.pdf#page=44)

## 复现

小型行缓冲用例使用一个记录字段作为扩展分支，并将 `0 to 7` 行地址与阈值 8 比较。选择寄存器显式初始化为 0 时，基线报告两条跨域和一条悬空依赖。候选仅保留一条真实的常规像素跨域，该跨域仍阻断严格验收。移除初值后，候选保留该分支的首拍告警。将阈值改为 7 时，地址能到达阈值，扩展分支未驱动的告警继续生效。启用扩展缓冲并把地址范围扩大到 `0 to 15` 后，两路像素与选择信号形成三条跨域。

本机 IR 对照另以有符号区间 `-8 to -2` 和降序区间 `5 downto 0` 检查六种预定义比较。固定输出与区间推导一致，能取到最低端点的 `signed_value <= -8` 保留动态比较。

## 原始工程

MiSTVGA 固定在提交 `6de2899da398524183b22484d996498793a50589`，分析原始 Arria V GX QPF、SDC，顶层 `a5gx_mistvga_top`，器件 `5AGXFB3H4F35C4`。缩放器 wrapper 将 `OHRES` 设为 2048，原始 `ascal.vhd` 给行地址分配 `0 to 2047` 的范围。四条主行缓冲写使能直接保留各自的 `o_wr` 位。输出行选择寄存器在第一次采样之后只会选择主缓冲。该寄存器在原始 VHDL 中未指定初值，首拍行为和 12 条对应的扩展缓冲告警仍保留。全工程的 IR 组合单元由 7,432 减至 7,419，329 条跨域路径及建议 SDC 逐项一致，两版均报告 52 条警告。 [缩放器源文件与许可](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/ip/ascal.vhd) · [原始 wrapper](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/rtl/ascal_1080p.sv) · [原始 SDC](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/a5gx_mistvga.sdc)

OV13850 的 CSI2Rx 工程对照使用同一份 MIG 仿真网表和 XDC，两版均报告 346 条跨域和 124 条警告，时钟分析、路径和建议 SDC 一致。 [输入与许可记录](stage-macos-xci-block-memory-width.md)

按 `tools/ci/sv-corpus.sh` 和 `tools/ci/vhdl-corpus.sh` 列出的 109 个工程配置对照策略 178 与 179。Atari800 MiSTer、f32c ULX3S SDRAM、MiSTVGA 和 SURF PGP3 GTH 的变化局限于 RTL 报告，表现为组合节点减少、冗余使能简化或生成节点重新编号。所有配置的 CDC 路径、诊断、建议 SDC 和严格验收结论一致，两版均报告 2,830 条 `CDC-UNDRIVEN`。

## 本地验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。OpenCDC 版本为 0.96.1，Release 构建启用警告即错误。专项 CTest 通过 209 项，完整 CTest 通过 996 项。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/vhdl-range-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/vhdl-range-packages"
opencdc analyze MiSTVGA/fpga/a5gx/a5gx_mistvga.qpf --require-clean --quiet --json mistvga.json --suggest-sdc mistvga.sdc
opencdc analyze ov13850-netlist.ocdc.json --require-clean --quiet --json ov13850.json --suggest-sdc ov13850.sdc
```

DMG 和 TGZ 均通过 arm64 架构、应用签名和 SHA-256 校验。原生 Cocoa 应用正确显示有初值与无初值的验收结果，并通过消息搜索、延迟列表及取消测试。包内 CLI 执行完整的 Strict CDC 回归。安装包使用本机 ad-hoc 签名。
