# macOS 精确比较产生的时钟下标

以 `bb0a9fb` 为基线，将 Strict CDC 更新至策略 220。Verilog 的 `===` 和 `!==` 比较包括 X/Z 在内的四态值，结果为 0 或 1。此前，当运行时精确比较的结果进入下一级查表时，分析仍可能把该地址视为不可核验，并从 CDC 分析中排除捕获寄存器。 [IEEE 1800-2017 §11.4.5 相等运算](https://fpga.mit.edu/6205/_static/F25/documentation/1800-2017.pdf#page=265)

下标证明核对比较涉及的实际驱动，再按二值结果核对下一级查表。遇到有明确填充语义且地址可能含 X/Z 的读取时，证明同时核验范围内的数据及填充值。普通等于比较仍按其四态结果处理。对于 `casez` 和 `casex`，通配位保持其语言语义，影响实际匹配的位继续核验驱动。工程清单与报告结构沿用现有格式。

## 定向对照

| 用例 | 策略 219 | 策略 220 |
|---|---|---|
| 两个比较结果都选中 A | 捕获寄存器未解析 | 同域，严格验收通过 |
| 两个比较结果都选中 B | 捕获寄存器未解析，零条跨域路径 | 恢复并阻断 `top.launch` 到 `top.q` 的 A→B 异步路径 |
| `===`、`!==` 或嵌套读取后选中不同的时钟 | 捕获寄存器未解析 | 保留物理捕获域、跨域路径和切换边沿诊断 |
| `casez` 或 `casex` 屏蔽无关位后选中不同的时钟 | 捕获寄存器未解析 | 通配匹配继续使用有效比较位，报告切换风险 |
| 已核验的二态转换作为查表地址 | 报告切换风险 | 同一切换路径继续报告 |
| 普通等于可能返回 X，或精确比较的有效操作数缺少驱动 | 捕获寄存器未解析，阻断验收 | 同样保留未解析覆盖阻断 |

## macOS 构建和回归

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 离线构建 Release。全部 1,004 项 CTest 通过。

OpenCDC 0.96.1 DMG 通过镜像校验、应用签名和 SHA-256 校验。挂载后在包内运行 CLI 和 Cocoa 应用，两个入口均通过同域用例，并阻断异步用例中的同一条 A→B 路径。二者均为 arm64，最低部署目标为 macOS 15.0。

## 固定工程对照

策略 219 和 220 分别复跑 109 个固定工程配置。时钟报告、CDC 路径、诊断、验收、命令退出码和建议 SDC 逐项一致。两轮均报告 1,352 条未驱动依赖诊断。

SystemVerilog 工程脚本通过 65 项检查，VHDL 工程脚本通过 49 项检查。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config "$build_dir/CPackConfig.cmake" -C Release -G DragNDrop
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
