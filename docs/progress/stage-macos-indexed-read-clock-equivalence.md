# macOS 动态读取的同源时钟

以 `3dd3449` 为基线，将 Strict CDC 更新至策略 207。动态下标读取用作时钟时，分析先证明下标来自已知二进制位或可核验的运行时驱动，再核对所有可能的编码均落在数组或切片范围内。经过实例连线、固定选择和反相后，所有可达位若仍指向同一物理来源与极性，便沿该来源追踪。所有可达位均为同一常量时，采用对应的停止时钟或非二值诊断。生成时钟的物理源核对共用这项证明。

不同来源、相反极性、可能越界和未驱动的下标继续按待核验的时钟处理。显式 X/Z 下标仍阻断验收，时钟声明也会报告该非二值来源。地址求值使用二进制 RTL 模型，证明超过追踪上限时保留待核验状态。此阶段验证的是 RTL 信号来源与边沿，布线延迟及实际器件时序仍由独立时序验证确定。

## 定向对照

跨实例的 SystemVerilog 用例让运行时地址只能选择偶数位，奇数位连接另一时钟。

| 用例 | 策略 206 | 策略 207 |
|---|---|---|
| 可达位均连接反相后的 A，包含组合下标、65 位有符号下标、嵌套读取 | 捕获时钟无法解析 | 四个用例均解析为 A 下降沿并通过 |
| 可达位均连接反相后的 B，采样从 A 发出的数据 | 捕获寄存器被跳过 | 报告一条 A 到 B 下降沿跨域，阻断验收 |
| Quartus 方言二分频的物理源来自同源反相读取 | 主时钟关系和 Tcl 周期条件待核验 | 主时钟为 A，周期 20 ns，波形边沿为 5 ns 和 15 ns，验收通过 |
| 可达位的来源或极性不同、下标可能越界或依赖未驱动信号 | 无法解析 | 仍阻断验收 |
| 可达位均为低电平或均为 Z | 无法解析 | 分别报告停止时钟和非二值 Z |
| 含显式 X 的下标所驱动的时钟带有 SDC 声明 | 建立了声明的时钟域，路径关系待核验 | 诊断非二值下标并标记时钟未解析 |

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。离线 Release 构建通过全部 999 项 CTest。DMG 通过镜像校验、应用签名和 SHA-256 核验。包内 CLI 与 Cocoa 应用均通过同域用例、拦截 A 到 B 下降沿跨域，两个程序的最低部署目标均为 macOS 15.0。

对照策略 206 复跑 109 个固定工程配置。严格验收、时钟报告、CDC 路径和建议 SDC 均一致，未驱动依赖诊断均为 1,352 条。

SystemVerilog 和 VHDL 工程脚本分别通过 65 项和 49 项检查，原有断言全部通过。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
