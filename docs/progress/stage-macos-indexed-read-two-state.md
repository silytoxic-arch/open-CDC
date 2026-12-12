# macOS 二态读取边界

以 `a017a26` 为基线，将 Strict CDC 更新至策略 217。二态 bit-select 的无效下标产生 0，显式把四态读取结果转成二态时也将 X/Z 转成 0。策略 216 对这类读取保留四态未知值，可能导致后续查表时钟未解析并漏掉真实的异步路径。 [IEEE 1800-2017 §11.5.1 bit-select](https://fpga.mit.edu/6205/_static/F25/documentation/1800-2017.pdf#page=280) · [§6.11.2 二态转换](https://fpga.mit.edu/6205/_static/F25/documentation/1800-2017.pdf#page=105)

原生二态读取和显式转成二态的读取分别记录零填充和数据转换。有效范围内的位保持原位置，缺失位提供零值。候选地址既可返回有效数据又可补零时，数据依赖分析保留两类候选。直接分析到的越界读取继续报告范围诊断，仍可验证的时钟来源继续参与 CDC 分析。

## 定向对照

| 用例 | 策略 216 | 策略 217 |
|---|---|---|
| 二态读取越界后作为查表下标 | 捕获时钟未解析 | 零值选中 B 时钟，恢复并阻断一条 A→B 异步跨域 |
| 二态读取的地址确定含 X，或显式把越界的四态结果转成二态 | 捕获时钟未解析 | 按零值追踪到实际捕获时钟 |
| 四态数据端的 X/Z 经显式二态读取转换 | 捕获时钟未解析 | 两个候选均转换为零，恢复真实跨域 |
| 部分越界的直接时钟读取 | 已知分支和未解析分支参与覆盖诊断 | 保留有效时钟和零值分支，继续报告越界及切换边沿 |
| 四态时钟读取完全越界 | 阻断验收 | 同一覆盖缺口继续阻断验收 |
| 同一二态部分切片的补零位和有效位分别用于选时钟 | 补零位未解析，有效位进入待核验切换域 | 分别按零值和有效位核对捕获时钟 |
| 二态读取完全越界并直接送入寄存器数据端 | 报告数据端的越界诊断 | 保留诊断和严格阻断 |

IR 定向测试核对同一个部分切片的四态填充、原生二态补零、X 下标和范围内 Z 值的显式转换。

## macOS 构建和回归

在 macOS 15.3.1 arm64 上使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 完成离线 Release 构建。全部 1,004 项 CTest 通过。

OpenCDC 0.96.1 DMG 通过镜像、应用签名和 SHA-256 校验。包内 CLI 和 Cocoa 应用均通过零值选中同域时钟的用例，并报告零值选中 B 时钟时的 A 到 B 异步跨域。两个程序的最低部署目标均为 macOS 15.0。

## 固定工程对照

使用策略 216 和 217 本地复跑 109 个固定工程配置。时钟报告、CDC 路径、严格验收、命令退出码和建议 SDC 一致。两轮均报告 1,352 条未驱动依赖诊断。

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
