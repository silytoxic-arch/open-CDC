# macOS VHDL 父模块中的 Verilog 输出扩宽

以 `7b21df6` 为基线，将 Strict CDC 更新到策略 189。OpenCDC 对 VHDL 端口映射中的 Verilog 输出应用赋值位宽规则。整端口和打包字段使用各自声明的符号性。位选择和切片按无符号值扩宽，即使切片覆盖整个向量。符号扩展先取得子实例输出的符号位，再驱动父模块目标。较窄目标接收低位。双向连接必须等宽，位宽不等时在端口关联处报告 `VHDL-MIXED-WIDTH`。 [IEEE 1800-2017 表达式符号性](https://rfsoc.mit.edu/6S965/_static/F24/documentation/1800-2017.pdf#page=287) · [Vivado UG901 赋值扩展](https://docs.amd.com/r/en-US/ug901-vivado-synthesis/Assignment-Extension-Past-32-Bits)

这是 OpenCDC 对混合语言接线的建模规则。混合接口能否综合仍取决于源工程使用的工具及其端口类型和绑定规则。 [Vivado UG901 混合语言端口映射](https://docs.amd.com/r/en-US/ug901-vivado-synthesis/Port-Mapping-for-Verilog-Instantiated-in-VHDL)

## 最小复现

基线把两位 Verilog 输出接到五位 VHDL 信号时仅绑定低两位。VHDL 接收端在另一个时钟域读取高位，基线将该依赖报为未驱动。无符号正例补零后通过。升序有符号端口和嵌套打包结构的有符号字段各保留一条 `CDC-002`。两条路径的接收端均为 `top.sample`，发射端分别是 `top.u.s` 和 `top.u.payload`。

| 连接 | 基线 | 候选 |
|---|---|---|
| 无符号整端口、有符号端口的整宽切片或单比特选择 | 退出 5，高位未驱动 | 退出 0，高位补零 |
| 有符号整端口和嵌套有符号字段 | 退出 5，零条跨域 | 退出 5，各一条跨域 |
| 较窄的标量目标 | 退出 5，位宽告警 | 退出 0，保留输出最低位 |
| 父模块另有驱动与补零高位重叠 | 退出 5，位宽告警 | 退出 1，报多驱动 |
| 双向端口与目标位宽不同 | 退出 5，位宽告警 | 退出 1，在端口关联处报错 |

六个单向接线用例还与等价的原生 SystemVerilog 接线对照，退出状态、跨域的发射和接收端及命中规则均一致。IR 断言检查扩宽段重复子输出的最高位，并核对嵌套字段旁边的独立接线。

## 固定工程

Microwatt 使用固定提交 `f341bed306a9a7281bf65200df8cc1f0a002617d` 的 Arty A7-100 JTAG 配置，顶层 `toplevel`，器件 `xc7a100ticsg324-1L`。夹具使用原始 `arty_a7.xdc` 和补充的 `mw_jtag.sdc`，启用 LiteDRAM、LiteEth 和 16550 UART。VHDL SoC 的 `uart_top` 实例把 Verilog 输出 `wb_dat_o` 接到 `uart0_dat8`，再由 VHDL 在外围扩展 Wishbone 数据。 [Microwatt 许可证](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/LICENSE) · [A7-100 配置](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/microwatt.core#L342) · [UART 接线](https://github.com/antonblanchard/microwatt/blob/f341bed306a9a7281bf65200df8cc1f0a002617d/soc.vhdl#L882)

Microwatt 配置的 172 条跨域路径逐项一致。以此前 DMG 内的 CLI 为基线，对照 109 个固定工程配置。除验收策略版本外，诊断、时钟分析、跨域路径、建议 SDC 和验收结论逐项一致。未驱动诊断均为 1,352 条。

原始 SystemVerilog 和 VHDL 语料脚本均返回 0，分别记录 65 项和 49 项通过。

## 本机构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误。完整 CTest 通过 996 项，含安装冒烟和符号位 IR 断言。测试和 CPack 中间产物使用临时 RAM 卷并在验证后卸载。三份旧 Cam2DVI 回归 JSON 经逐字节核对后改用文件系统透明压缩。

DMG 通过镜像完整性、SHA-256、本地应用签名、arm64 架构和系统 Tcl 链接检查。包内 CLI 与测试使用的二进制逐字节一致。CLI 和原生桌面应用均通过无符号扩宽正例，并对有符号扩宽反例报告一条阻断验收的跨域。CLI 和桌面的最低部署目标均为 macOS 15.0。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
GIT_ALLOW_PROTOCOL=file bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
GIT_ALLOW_PROTOCOL=file bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
