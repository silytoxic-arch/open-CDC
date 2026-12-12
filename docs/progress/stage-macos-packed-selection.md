# macOS 原生 SystemVerilog 打包数组位选

以 `c9d52b9` 为基线，将 Strict CDC 更新到策略 193。对固定的 slang v12.0 回移植上游打包数组类型修复。改变选择结果的符号性时保留声明边界，经过 typedef 的数组选择遵循同样规则。显式声明为有符号的数组和由有符号命名元素组成的数组有不同的符号性。后者的整个数组按无符号值处理，选出的命名元素保留其符号性。OpenCDC 在 VHDL 关联到 Verilog 端口时使用同一个元素类型。 [边界修复](https://github.com/MikePopoloski/slang/commit/a8449ecd31a74e3ea0aed09a11136a44f54abb1f) · [typedef 位选](https://github.com/MikePopoloski/slang/commit/dd27c56b63becc9ca52fc94722915c8a763b29c2) · [数组符号性](https://github.com/MikePopoloski/slang/commit/6e096aa65e5b00f1943822f3b8cfd308e6b9457e) · [类型匹配](https://github.com/MikePopoloski/slang/commit/4222e8f30cad030ae67d8f9070e9765510ab0192)

## 最小复现

| 夹具 | 策略 192 | 策略 193 |
|---|---|---|
| `logic signed [0:1][3:2] rows`，读 `rows[0][3]` | 错报越界，零条跨域 | 连接声明位，报告一条 A → B 的 `CDC-002` |
| 同一数组读 `rows[0][0]` | 错接一位并报告跨域 | 对原始范围 `[3:2]` 报告越界，零条跨域 |
| 较宽目标读取由命名有符号字组成的整个数组 | 错误符号扩展，报告跨域 | 高位补零，通过严格验收 |
| 较宽目标读取数组的一个命名有符号字 | 符号位跨域 | 同一条符号位跨域 |
| 读取通过 typedef 声明的有符号数组的匿名元素并扩宽 | 错误符号扩展，报告跨域 | 高位补零，通过严格验收 |
| 类型比较区分显式有符号数组和命名有符号元素的数组 | 类型被判相同，走到跨域分支 | 类型不同，选择常量分支 |

回归还核对升序负下界 `[-2:0]` 的索引切片、显式有符号数组的整值扩宽，以及 VHDL 关联中的整个数组、typedef 元素和嵌套位选。严格验收检查发射寄存器、接收寄存器、时钟对与 `CDC-002`。

## 固定工程

Microwatt 混合语言夹具固定到 `f341bed306a9a7281bf65200df8cc1f0a002617d`，使用 CC BY 4.0 许可证。Arty A7-100 JTAG 配置顶层为 `toplevel`，器件为 `xc7a100ticsg324-1L`，启用 LiteDRAM、LiteEth 和 16550 UART。夹具使用原始 `arty_a7.xdc` 和补充的 `mw_jtag.sdc`，包含 VHDL 实例化 Verilog `uart_top` 的接线。 [Microwatt 许可证](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/LICENSE) · [A7-100 配置](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/microwatt.core#L342) · [UART 接线](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/soc.vhdl#L882)

以此前 DMG 内的策略 192 CLI 对照 109 个固定工程配置。诊断、时钟分析、跨域路径、建议 SDC 和验收结论逐项一致，两版各有 1,352 条未驱动诊断。Microwatt JTAG 的 172 条跨域路径均一致。

原始 SystemVerilog 和 VHDL 语料脚本均返回 0，分别记录 65 项和 49 项通过。

## 本机构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3、slang v12.0 固定提交 `545f88b2ed3a2d20325fbd17413af177a6bca72f`。Release 构建启用警告即错误。首次配置时沙箱内 Qt 的 uic 无法完成 ARM NEON 探测，获准在本机重新配置后通过。完整 CTest 和 CPack 中间产物放在临时 RAM 卷。三份既有 Cam2DVI 回归 JSON 经逐字节核对后改用文件系统透明压缩。

从固定提交重新提取受影响的依赖源文件，连续运行两次 CMake 补丁加载。补丁在首次调用生效，第二次调用识别已应用的补丁。生成的源文件与本机构建使用的依赖源码逐字节一致。

独立源码目录与本机 Git 检出均已验证。另复现了一个离线加载边界。当无 Git 元数据的依赖归档位于另一个 Git 工作树中时，当前加载器的反向检查可能把上层 Git 跳过补丁误判为补丁已应用。本机安装包使用独立的依赖 Git 检出。

完整 CTest 通过 996 项。DMG 通过镜像完整性、SHA-256、应用签名、arm64 架构与系统 Tcl 链接检查。包内 CLI 与测试二进制逐字节一致。CLI 和原生桌面应用均通过整数组补零正例，并对合法内层位选的反例报告一条跨域阻断。CLI 和桌面的最低部署目标均为 macOS 15.0。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8
cmake -S . -B "$build_dir"
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
GIT_ALLOW_PROTOCOL=file bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
GIT_ALLOW_PROTOCOL=file bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
