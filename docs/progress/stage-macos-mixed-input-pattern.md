# macOS 混合语言输入赋值模式

基线为 `36cee27`，候选为 OpenCDC 0.96.1、Strict CDC 策略 188。SystemVerilog 在未知端口类型时无法独立解析无显式类型的赋值模式。连接到 VHDL 输入时，前端使用已求值的实例泛型得到端口位宽，再按从 `宽度 - 1` 到 `0` 的打包位视图绑定模式。位置、索引、默认和重复模式保留实际驱动信号。无法绑定的显式表达式以 `FE-MIXED-PORT` 报告连接位置并阻断验收。显式空连接和省略的输入使用 VHDL 声明中的默认值。 [IEEE 1800-2017](https://standards.ieee.org/ieee/1800/6700/) · [Vivado UG901 的 SystemVerilog 构造](https://docs.amd.com/r/2026.1-English/ug901-vivado-synthesis/SystemVerilog-Constructs)

## 最小复现

SystemVerilog 寄存器在时钟 A 下发射数据，VHDL 模块在异步时钟 B 下读取四位向量的最高位。端口声明默认值为零。旧版在解析显式赋值模式时丢失输入表达式，随后使用默认值，Strict CDC 返回 0。候选绑定模式并报告发射寄存器 `top.launch` 至捕获寄存器 `top.u.q` 的 `CDC-002`。

| 连接 | 基线 | 候选 |
|---|---|---|
| 默认、位置、索引、重复模式以及条件表达式中的模式 | 退出 0，零条跨域 | 各退出 5，各一条跨域 |
| 模式只把发射寄存器绑定到低位，接收端读取高位 | 退出 0 | 退出 0，零条跨域 |
| 四位输入只提供三个位置值 | 退出 0 | 退出 1，在实际连接行报告 `FE-MIXED-PORT` |
| 三位输入显式留空，五位输入省略 | 各位绑定声明默认值 | IR 确认分别绑定三位和五位零值 |

七个显式表达式用例还与等价的原生 SystemVerilog 接收模块对照，退出状态、跨域两端和命中规则均一致。

## 固定工程

NES MiSTer 使用固定提交 `49a0a662e244469ca77b2155746a066df704ffae` 的 `NES.qpf`，顶层 `sys_top`，器件 `5CSEBA6U23I7`，约束来自原始 `NES.sdc` 和 `sys/sys_top.sdc`。该工程同时包含原生 SystemVerilog 的 `hps_io` 数组模式输入和 Verilog 实例化 VHDL `statemanager` 的连接。该配置的 743 条跨域及诊断逐项一致。 [NES MiSTer 许可证](https://github.com/MiSTer-devel/NES_MiSTer/blob/49a0a662e244469ca77b2155746a066df704ffae/COPYING) · [原生赋值模式](https://github.com/MiSTer-devel/NES_MiSTer/blob/49a0a662e244469ca77b2155746a066df704ffae/NES.sv#L336) · [混合语言实例](https://github.com/MiSTer-devel/NES_MiSTer/blob/49a0a662e244469ca77b2155746a066df704ffae/rtl/nes.v#L980)

使用前一版 DMG 内的 CLI 对照 109 个固定工程配置。归一化策略版本后，诊断、时钟分析、跨域路径、建议 SDC 和严格验收结论逐项一致，未驱动告警均为 1,352 条。

原始 SystemVerilog 和 VHDL 语料脚本均返回 0，分别记录 65 项和 49 项通过。

## 本机构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误。完整 CTest 通过 996 项，含安装冒烟。测试和 CPack 中间产物位于临时 RAM 卷，验证后卸载并恢复原测试目录。三份旧 Cam2DVI 回归 JSON 经逐字节核对后改用文件系统透明压缩。

DMG 通过镜像完整性、SHA-256、应用 ad hoc 签名、arm64 架构和系统 Tcl 链接检查。包内 CLI 与全量 CTest 使用的二进制一致。Cocoa 应用和 CLI 均接受只读固定高位的用例，并在 `'{default:launch}` 反例中报告一条阻断验收的跨域。两个二进制的最低部署目标均为 macOS 15.0。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
GIT_ALLOW_PROTOCOL=file bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
GIT_ALLOW_PROTOCOL=file bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
