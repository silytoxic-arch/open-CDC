# macOS 动态写入结果用作查表地址

以 `5b3bc51` 为基线，将 Strict CDC 更新至策略 212。策略 211 碰到同时可能读取原值和替换值的动态写入时，无法证明输出位是二值地址，即使两种数据来源都已核实。使用该位查表获得的捕获时钟会标为未解析，导致对应寄存器从 CDC 路径报告中排除。

读取和写入共用二值地址证明以及可达地址计数。对写入结果逐位检查实际可达的替换数据，并在部分地址可能跳过该位时检查保留的原值。运行时可能越界的写入继续按既有 IR 规则保留原值。检查保留原有的递归和访问上限。

## 定向对照

| 用例 | 策略 211 | 策略 212 |
|---|---|---|
| SystemVerilog 和 VHDL 的动态单比特写入产生二值查表地址 | 捕获时钟未解析 | 两种前端均恢复同域时钟，通过严格验收 |
| 可达查表位均连接 B，数据由 A 发出 | 因捕获时钟未解析而排除该路径 | 报告并阻断一条真实的 A→B 异步路径 |
| 两个合法切片位置都覆盖同一位，该位的初始值是 X | 捕获时钟未解析 | 只核对两个可达的替换位，同域用例通过 |
| 部分写入地址越界，原值是已知二值 | 捕获时钟未解析 | 核对原值和替换值，同域用例通过 |
| 可能保留 X 原值、写入 Z 或使用含 X 的写入地址 | 捕获时钟未解析 | 三种用例均保留阻断 |
| 同源地址位使含 Z 的写入无法覆盖被查表使用的位 | 沿原值追踪，同域用例通过 | 同域用例继续通过 |

另将同域用例的查表输入从 `{a,a}` 改为 `{b,a}` 复跑。策略 212 建立采样时钟，报告切换可能引入捕获沿，并保留一条时序关系待核验的跨域路径。

## macOS 构建和回归

在 macOS 15.3.1 arm64 上使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 完成离线 Release 构建。全部 1,001 项 CTest 通过。

OpenCDC 0.96.1 DMG 通过镜像、应用签名和 SHA-256 校验。从挂载镜像运行 CLI 和 Cocoa 应用，同域用例均通过，真实的 A 到 B 异步路径均阻断验收。两个程序的最低部署目标均为 macOS 15.0。

## 固定工程对照

使用策略 211 和 212 本地复跑 109 个固定工程配置。时钟报告、CDC 路径、严格验收、命令退出码和建议 SDC 一致。两轮均报告 1,352 条未驱动依赖诊断。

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
