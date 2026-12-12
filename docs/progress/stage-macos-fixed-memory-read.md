# macOS 固定读地址与 CDC 存储位

基线为本地提交 `64cb154` 和 Strict CDC 策略 173。本阶段升级至策略 174。分析可以沿实例端口、别名及受支持的固定逻辑证明完整的二进制读地址，并按实例使用实际的数据位范围。依赖图、路径证据和指纹使用同一组读取位。可达的固定元素越界会发出 `CDC-INDEX-OUT-OF-RANGE`，Strict CDC 将它列为 `out-of-range-indexed-reads`。

运行时选择、含未知位或高阻位的地址，以及只和数组边界部分重叠的固定多位选择，继续按保守依赖处理。地址解析沿用现有常量证明，目前最多 64 位。

本阶段的对照用索引 0 读取固定零值、索引 1 读取固定一值，再分别与异域数据相与。零值分支曾被报告为跨域，后续修复见 [固定读取后的门控与时钟阶段记录](stage-macos-indexed-read-constant.md)。

## 原始工程

沿用 CSI2Rx 固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937`，顶层 `ov13850_demo`，器件 `xc7k325tffg900-2`，使用上游自带的 MIG 仿真网表和原始 XDC。完整工程的两版均报告 346 条路径、124 条警告和 320 条未知时钟关系跨域。CDC 报告、时钟报告和建议 SDC 一致。两版的严格验收均以退出码 5 阻断。 [原始 XCI、工程和许可记录](stage-macos-xci-block-memory-width.md)

独立的固定地址验证载入同一对原始 `blk_mem_gen` 8.3 XCI。验证顶层使两份模型使用异步读写时钟，固定将输入帧缓冲的 B 口接到地址 3，将输出帧缓冲的 B 口接到地址 13。输出帧缓冲的读取路径由 256 位细化为 64 位，输入帧缓冲保留完整的 256 位输出。两条真实跨域继续阻断严格验收，源位依赖现在可以完整生成指纹供豁免核对。

```sh
opencdc analyze ov13850-netlist.ocdc.json --require-clean --quiet --json report.json --suggest-sdc suggested.sdc
opencdc analyze ov13850-fixed-buffer.ocdc.json --require-clean --quiet --json buffer.json
```

## 回归

CLI 用父级固定地址选择同域数据，基线报告假跨域并退出 3，候选通过严格验收。负用例覆盖选择异域数据、运行时地址、地址中的未知位和固定越界。独立测试验证同一个模块的两个实例读取不同的负索引，及异宽 XCI 在固定与可变地址下的实际读取位。

285 项专项 CTest 和 995 项完整 CTest 全部通过。109 个固定 SystemVerilog 和 VHDL 工程配置的对照中，路径、时钟、诊断、验收结论和建议 SDC 一致。两版都报告 2,830 条 `CDC-UNDRIVEN`。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3。Release 启用警告即错误，应用版本为 0.96.1。

DMG 和 TGZ 均通过包完整性、签名、arm64 架构、系统 Tcl 链接、原生 Cocoa 验收、完整 CLI Strict CDC 回归和 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/fixed-memory-read-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/fixed-memory-read-packages"
```
