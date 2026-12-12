# macOS 动态写入未覆盖位的追踪

以 `3ce3e24` 为基线，将 Strict CDC 更新至策略 206。动态写入若无法覆盖被采样的一位，时钟、生成时钟的物理源和常量分析均沿该位的写入前来源追踪。可达写入使用与 CDC 路径相同的地址筛选，包括实例连线已证明的地址位和重叠切片。即使写入数据来自另一个时钟域，也不能改变写入范围之外的位。

动态写入仍可能覆盖时钟时，时序关系仍待核验。显式 X/Z 地址沿用保守分析。来自原值的固定电平或 X/Z 分别保留对应的时钟诊断。

## 定向对照

使用跨实例的 SystemVerilog 两位切片写入，运行时地址的最低位恒为一，因此位 0 始终保留原值，位 2 仍可能被从地址 1 开始的写入覆盖。

| 用例 | 策略 205 | 策略 206 |
|---|---|---|
| 位 0 传递 A，寄存器在 A 下降沿采样同域数据 | 捕获时钟无法解析 | 解析为 A 下降沿，验收通过 |
| 位 0 传递 B，采样从 A 发出的数据 | 捕获时钟无法解析，路径被跳过 | 报告一条 A 到 B 下降沿路径，阻断验收 |
| 位 0 作为二分频时钟的源 | 无法核验源和 Tcl 周期条件 | 确认主时钟 A，周期 20 ns，验收通过 |
| 位 2 可被重叠切片写入，或地址含显式 X | 捕获时钟无法解析 | 仍阻断验收 |
| 位 0 传递固定低电平 | 捕获时钟无法解析 | 报告停止时钟 |
| 位 0 传递 X | 捕获时钟无法解析 | 报告非二值 X，仍阻断验收 |
| 写入无法覆盖恒低使能 | 误报一条 A 到 B 路径 | 验收通过 |
| 写入可能拉高使能 | 报告一条 A 到 B 路径 | 同一条路径仍阻断验收 |

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。离线 Release 构建通过全部 999 项 CTest。DMG 通过镜像校验、应用签名和 SHA-256 复核。包内 CLI 和 Cocoa 应用都通过同域用例并拦截 A 到 B 下降沿跨域。CLI 和应用的最低部署目标为 macOS 15.0，两者均链接系统 Tcl。

对照策略 205 复跑 109 个固定工程配置。严格验收、时钟报告、CDC 路径和建议 SDC 均一致。未驱动依赖诊断保持 1,352 条。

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
