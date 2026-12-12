# macOS 混合语言输出位宽

以 `a13fc9c` 为对照，将 Strict CDC 更新到策略 186。Verilog 或 SystemVerilog 实例化 VHDL 时，显式输出连接在绑定实际端口宽度后应用赋值的位宽规则。逻辑向量和整个记录向高位补零，有符号数从 VHDL 输出自身的符号位扩展。较窄的目标保留输出低位。符号扩展先于父层网络解析，因此父层低位的其他驱动不会成为补位源。显式双向连接宽度不同时，在实例处报告 `FE-MIXED-PORT`。 [SystemVerilog IEEE 1800-2017 §23.3.3.8](https://standards.ieee.org/ieee/1800/6700/)

本阶段采用 OpenCDC 对 Verilog 父模块的赋值规则。各厂商可接受的混合端口类型有各自的范围。例如 Vivado 综合列出的类型包括 `std_logic_vector`，而 Vivado 仿真还列出了 `signed`。 [Vivado 综合 UG901](https://docs.amd.com/r/en-US/ug901-vivado-synthesis/Port-Mapping-for-VHDL-Instantiated-in-Verilog) · [Vivado 仿真 UG900](https://docs.amd.com/r/2024.2-English/ug900-vivado-logic-simulation/Port-Mapping-and-Supported-Port-Types)

## 最小复现

| 测试 | 基线 | 候选 |
|---|---|---|
| 无符号向量和单字段有符号记录接宽目标，另有一组截断接线 | 退出 5，补位误报未驱动 | 退出 0，IR 显示高位补零、低位绑定 |
| 升序有符号输出扩宽，父层符号位还有独立驱动 | 退出 5，补位报未驱动，零条跨域 | 退出 5，报告一条从 `top.u.s` 到 `top.sample` 的跨域 |
| 父层另外驱动无符号输出的高位 | 退出 0 | 退出 1，`IR-MULTIDRIVER` |
| 显式双向端口与目标位宽不同 | 退出 0 | 退出 1，`FE-MIXED-PORT` |

现有原生 Verilog 有符号与无符号扩宽用例继续通过。绑定仍适用既有的 SystemVerilog 通配符匹配规则。

## 固定工程

Genesis MiSTer 使用固定提交 `adc0c42cfb1fa5d484cc8566767f7d68982bc44a` 的 `Genesis.qpf`，顶层 `sys_top`，器件 `5CSEBA6U23I7`，约束为原始 `Genesis.sdc` 和 `sys/sys_top.sdc`。VHDL 子模块 SVP 的 `ROM_A(20 downto 1)` 接到 SystemVerilog 目标 `ROM_ADDR2[24:1]`，上方四位补零。旧版对实际被读取的 `ROM_ADDR2[21]` 报未驱动。候选移除该告警，657 条跨域路径保持逐项一致。 [许可证](https://github.com/MiSTer-devel/Genesis_MiSTer/blob/adc0c42cfb1fa5d484cc8566767f7d68982bc44a/LICENSE) · [VHDL 端口](https://github.com/MiSTer-devel/Genesis_MiSTer/blob/adc0c42cfb1fa5d484cc8566767f7d68982bc44a/rtl/SVP/SVP.vhd#L24) · [SystemVerilog 实例](https://github.com/MiSTer-devel/Genesis_MiSTer/blob/adc0c42cfb1fa5d484cc8566767f7d68982bc44a/rtl/system.sv#L716)

109 个固定配置用前一版安装镜像内的 CLI 作基线。唯一差异是 Genesis MiSTer 的一条诊断及其统计和验收阻断计数。全组未驱动告警由 1,353 条降至 1,352 条，时钟分析、跨域路径、建议 SDC 和通过或失败的结论一致。原始 SystemVerilog 语料脚本新增断言，确保该 ROM 地址的上方四位没有悬空告警。

## 本机构建

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.8.3。Release 构建启用警告即错误。完整 CTest 通过 996 项，含安装冒烟。通过直接挂载临时 RAM 卷保留测试夹具路径，减少工作盘占用。

原始 SystemVerilog 和 VHDL 语料脚本均返回 0，分别记录 65 项和 49 项通过。为留出最终镜像所需的空间，四份旧 Cam2DVI 回归 JSON 经过逐字节校验后改用文件系统透明压缩。

CPack 从 RAM 卷生成 DMG。本地镜像通过 `hdiutil verify`、SHA-256、应用 ad hoc 签名、arm64 架构及系统 Tcl 链接检查。CLI 与完成全量测试的可执行文件逐字节一致。原生 Cocoa 桌面和 CLI 均通过无符号正例，并在有符号反例中报告一条阻断验收的真实跨域。两个可执行文件的最低部署目标均为 macOS 15.0。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
GIT_ALLOW_PROTOCOL=file bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
GIT_ALLOW_PROTOCOL=file bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
