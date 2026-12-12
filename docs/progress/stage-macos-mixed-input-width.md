# macOS 混合语言输入位宽

以 `f9a5370` 为对照，将 Strict CDC 更新到策略 187。SystemVerilog 实例化 VHDL 时，前端先解析输入端口声明及实例的泛型。对需要扩宽的整型连接，使用已解析的端口位宽在 Slang 中重新绑定赋值表达式。赋值上下文可以扩宽算术操作数，表达式的符号性决定如何填充高位。显式转换和定宽转换按原表达式的规则处理，`'0`、`'1`、`'x` 和 `'z` 则按目标宽度填充。 [SystemVerilog IEEE 1800-2017](https://standards.ieee.org/ieee/1800/6700/) · [Vivado UG901 赋值扩展规则](https://docs.amd.com/r/2024.2-English/ug901-vivado-synthesis/Assignment-Extension-Past-32-Bits)

## 最小复现

VHDL 实例在时钟 B 下读取输入的高位。SystemVerilog 发射寄存器在独立的时钟 A 下更新，两个时钟显式设为异步。旧版按实际表达式的自然位宽生成 IR，再一律补零。候选与旧版的对照如下。

| 输入写法 | 基线 | 候选 |
|---|---|---|
| 两位有符号寄存器接五位输入 | 退出 0，零条跨域 | 退出 5，一条跨域 |
| `$signed` 转换后的同宽表达式 | 退出 0，零条跨域 | 退出 5，一条跨域 |
| 两位加法结果接五位输入，接收端读取进位 | 退出 0，零条跨域 | 退出 3，一条组合逻辑跨域 |
| 显式无符号转换或显式截断加法 | 退出 0，零条跨域 | 退出 0，零条跨域 |
| `'1`、`'0`、`'x`、`'z` 连接四个独立参数化的实例 | 只保留字面量最低位，其余补零 | 按各实例宽度填充对应位值 |

回归检查三条路径的发射寄存器 `top.launch` 和接收寄存器 `top.u.q`，检查接受用例的返回状态，并在 IR 中核对各实例的填充值。现有通配符连接宽度校验、默认值和输出扩宽夹具继续适用。

将六组夹具的接收模块替换成等价的原生 SystemVerilog 模块，再通过同一 CLI 运行。跨域路径的两端和命中的规则、严格验收结论以及四类字面量的位值都与混合语言候选一致。

## 固定工程

NES MiSTer 使用固定提交 `49a0a662e244469ca77b2155746a066df704ffae` 的 `NES.qpf`，顶层 `sys_top`，器件 `5CSEBA6U23I7`，约束取自 `NES.sdc` 和 `sys/sys_top.sdc`。Verilog 发出的两位无符号 `savestate_number` 接到 VHDL `statemanager` 的 `integer` 输入，仍使用无符号补位。该工程的 743 条跨域及现有告警逐项一致。 [NES MiSTer 许可证](https://github.com/MiSTer-devel/NES_MiSTer/blob/49a0a662e244469ca77b2155746a066df704ffae/COPYING) · [Verilog 实例](https://github.com/MiSTer-devel/NES_MiSTer/blob/49a0a662e244469ca77b2155746a066df704ffae/rtl/nes.v#L980) · [VHDL 端口](https://github.com/MiSTer-devel/NES_MiSTer/blob/49a0a662e244469ca77b2155746a066df704ffae/rtl/statemanager.vhd#L19)

使用前一版 DMG 内的 CLI 对照 109 个固定工程配置。归一化策略版本后，诊断、时钟分析、跨域路径、建议 SDC 和严格验收结论逐项一致，未驱动告警均为 1,352 条。

原始 SystemVerilog 和 VHDL 语料脚本均返回 0，分别记录 65 项和 49 项通过。

## 本机构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误。完整 CTest 通过 996 项，含安装冒烟。测试和 CPack 中间产物位于临时 RAM 卷。三份旧 Cam2DVI 回归 JSON 经逐字节核对后改用文件系统透明压缩。

DMG 通过镜像完整性、SHA-256、本地应用签名、arm64 架构和系统 Tcl 链接检查。包内 CLI 与全量 CTest 使用的二进制一致。原生桌面和 CLI 都通过显式无符号用例，都会阻断有符号跨域反例。两个二进制的最低部署目标均为 macOS 15.0。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
GIT_ALLOW_PROTOCOL=file bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
GIT_ALLOW_PROTOCOL=file bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
