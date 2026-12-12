# macOS Gray 步长与同步器结构豁免

基线为 `c74d911`。Gray 同步器的第一拍输出触发 CDC-002 时，结构判定跳过了未验证的源端步长。在四位复现中，计数器每次可加 1 或 3。只豁免 CDC-002 后，基线严格退出 0。

策略 272 在结构条件失败时继续记录无法证明的 Gray 步长。相同输入及豁免现在严格退出 5，报告保留原有路径指纹、结构证据、有效豁免和未验证协议。已证实步长最多为 1 的对照仍可用 CDC-002 豁免通过。未豁免的旁路同时记录结构违规和协议阻断。普通分析退出 0。

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.10.3。Release 构建启用编译警告即错误。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
```

- Icarus Verilog 13.0 对照了连续两次计数。二进制步长 3 的用例一次改变 3 个 Gray 位，步长 1 的用例改变 1 个 Gray 位。
- CLI 回归覆盖旁路豁免后的未核验步长、已经验证的步长，以及只输出最后一级的未核验对照。全量 1,113 项 CTest 通过，用时 45.63 秒。161 项桌面用例串行执行，进程峰值为 1，结束后无残留测试进程。
- 固定提交 `77320a9471d19c7dd383914bc049e02d9f4f1ffb` 的 verilog-ethernet RGMII 工程包含 30 条 CDC 路径，其中 4 条 Gray 路径。Verilog 和 VHDL 异步 FIFO 示例各有 4 条 CDC 路径，其中各 2 条 Gray 路径。三个输入的时钟、路径、诊断、展开和 RTL 结果均一致。
