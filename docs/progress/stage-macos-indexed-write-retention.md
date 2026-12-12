# macOS 动态写入的旧值依赖

以 `8d7ec84` 为基线，将 Strict CDC 更新至策略 214。动态位置的两位切片写入可以在每个合法地址上都覆盖同一输出位。此前数据依赖分析仍纳入该位的旧值，可将一条实际无法发生的 A→B 路径报告为违规。

按单元缓存已核验的物理二值地址集合，再按采样位比较覆盖它的可达写入位置与完整地址集合。该位的直接依赖与同时读取组合共用这一判断。存在跳过、越界或未核验地址时，保留旧值。按整字汇总的大向量仍保守追踪输入集合。

## 定向对照

| 用例 | 策略 213 | 策略 214 |
|---|---|---|
| 两个可达窗口必定替换采样位，替换数据和地址均在 B | 误报旧值的一条 A→B 路径 | 同域用例通过 |
| 65 位有符号地址只编码 0 和 −1，两个位置均覆盖采样位 | 同样误报旧值 | 同域用例通过 |
| 替换数据在 A 发出 | 旧值和替换数据各报告一条跨域 | 保留替换数据的一条真实跨域 |
| 写入地址在 A 发出，替换数据在 B | 旧值和地址各报告一条跨域 | 保留地址的一条真实跨域 |
| 一个可达地址越界，导致采样位保留旧值 | 报告一条真实旧值跨域 | 保留同一路径 |
| 地址来自未驱动信号 | 报告旧值跨域及未驱动依赖 | 保留路径和未驱动诊断 |

另将旧值换成未驱动信号对照分析。必定覆盖时，策略 214 移除不可达的未驱动依赖并通过验收。地址可能越界时，未驱动依赖仍阻断验收。

## macOS 构建和回归

在 macOS 15.3.1 arm64 上使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 完成离线 Release 构建。全部 1,001 项 CTest 通过。

OpenCDC 0.96.1 DMG 通过镜像、应用签名和 SHA-256 校验。从挂载的镜像运行 CLI 和 Cocoa 应用，旧值必定被覆盖的同域用例通过，真实的替换数据 A 到 B 异步路径仍阻断验收。两个程序的最低部署目标均为 macOS 15.0。

## 固定工程对照

使用策略 213 和 214 本地复跑 109 个固定工程配置。时钟报告、CDC 路径、严格验收、命令退出码和建议 SDC 一致。两轮均报告 1,352 条未驱动依赖诊断。

SystemVerilog 工程脚本通过 65 项检查，VHDL 工程脚本通过 49 项检查。两套脚本的既有断言全部通过。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
