# macOS Verilog 输出端口扩宽

本阶段以 `0f7058b` 为基线，将 Strict CDC 从策略 183 更新到 184。原生 Verilog 和 SystemVerilog 实例的整数输出连接到更宽的目标时，无符号值补零，有符号值从子模块的符号位延伸。符号延伸发生在父层网络的驱动解析之前。父层低位有其他驱动时，高位仍依赖原来子模块的符号位。扩宽只依据已解析的整数输出类型。 [IEEE 1800-2017 §23.3.3 与 §23.3.3.8](https://fpga.mit.edu/6205/_static/F25/documentation/1800-2017.pdf#page=716)

## 复现

旧版把两位无符号输出连到五位信号后，只能沿低两位追踪，采样高位时产生 `CDC-UNDRIVEN`。候选将高三位连接到 0，最小用例通过严格验收。针对拼接目标的回归同时核对低两位仍绑定原始输出。

有符号反例中，父层为可解析的网络，另一时钟域的触发器同时驱动父层低位。采样延伸高位仍只报告从 `top.u.value` 到 `top.sample` 的 `CDC-002` 单级跨域，Strict CDC 以退出码 5 阻断。该用例也覆盖 Slang 对有符号输出产生的嵌套连接转换。

## 原始工程

使用 Corundum 固定提交 `1ca0151b97af85aa5dd306d74b6bcec65904d2ce` 的 ZCU106 PCIe 配置，顶层 `fpga`，器件 `xczu7ev-ffvc1156-2-e`，源码和 XDC 取自原始 Makefile。两个接口中的事件源、接收描述符出队响应和接收描述符请求各少一条高位悬空告警，合计 6 条。215 条跨域路径与旧版逐项一致，原有流控依赖及配置中缺失的 PCIe IP 仍进入审查。 [Corundum 许可](https://github.com/corundum/corundum/blob/1ca0151b97af85aa5dd306d74b6bcec65904d2ce/LICENSE) · [ZCU106 工程配置](https://github.com/corundum/corundum/blob/1ca0151b97af85aa5dd306d74b6bcec65904d2ce/fpga/mqnic/ZCU106/fpga_pcie/fpga/Makefile)

Chiplab 对照中的 AXI ARLOCK 和 UART RID 共少两条悬空告警。Template MiSTer 将默认 63 位的 LFSR 输出接到 64 位 `rnd`，最高位现在补零。 [Chiplab 原始顶层](https://github.com/loongson-community/chiplab/blob/810be643c83a47c26c7f06de2c3be652c9f44f73/chip/soc_demo/loongson/soc_top.v) · [MiSTer LFSR](https://github.com/MiSTer-devel/Template_MiSTer/blob/e901a9fa6548f4eb024619357b89d48be94fd9f8/rtl/lfsr.v#L3-L6)

109 个固定工程配置的对照共移除 9 条 `CDC-UNDRIVEN`，总数由 1,362 降至 1,353 条。没有新增诊断。所有配置的时钟分析、跨域明细、建议 SDC 及严格验收结论逐项一致。

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。OpenCDC 0.96.1 的 Release 构建启用警告即错误。完整 CTest 通过 996 项，含新增位宽验收、Qt 和安装冒烟。

SystemVerilog 及 VHDL 语料脚本均返回 0，覆盖 109 个工程配置、三项 Gowin 专项检查和 43 个独立 XCI 检查。

CPack 生成并验证 DMG 后，从镜像内同一份签名目录生成 TAR.GZ，两个包均通过 SHA-256、arm64 架构、应用签名及系统 Tcl 链接检查。包内 CLI 与完整 CTest 使用的可执行文件逐字节一致。分别从两种包执行无符号正例和有符号反例，再检查 Cocoa 消息搜索、最大延时和取消。应用使用本机 ad-hoc 签名。

```sh
build_dir=../macos-local/build
corpus_root=../..
LC_ALL=en_US.UTF-8 cmake --build "$build_dir" --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir "$build_dir" -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
